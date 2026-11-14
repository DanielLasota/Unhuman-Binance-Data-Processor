# Binance Data Sink — projekt architektury C++ v0.2

**Data:** 25 października 2026  
**Status:** propozycja po analizie statycznej dziewięciu plików Python; NIE wynik benchmarku ani deklaracja osiągnięcia 100 mln wiadomości/s.  
**Zakres:** throughput, przekazanie Client → placex, poprawność rotacji websocketów, timestamping, retencja, JSON → ZIP → Backblaze B2.

## 1. Decyzje nadrzędne

1. Jeden proces C++ jako wariant bazowy; sześć wątków IngressWorker, każdy przypięty do osobnego CPU 1–6. CPU 0 obsługuje collector i wszystkie pozostałe zadania w wariancie siedmiu CPU. Numer CPU oznacza identyfikator logiczny, a nie potwierdzony fizyczny rdzeń.
2. `placex[i]` jest **kanałem komunikacji**, nie archiwum: bounded SPSC ring przenoszący `BatchRef`. Payload pozostaje w prealokowanych, stabilnych blokach pamięci. Nie tworzymy jednej wspólnej kolejki MPSC.
3. `put(msg, ts)` nie kopiuje całego payloadu tylko wtedy, gdy `msg` już znajduje się w pamięci o kontrolowanym czasie życia. Przekazanie widoku na bufor, który biblioteka zaraz nadpisze, nie jest poprawnym zero-copy.
4. `TradeQueue` i `DifferenceDepthQueue` stają się filtrami/maszynami stanów per instrument. Nie są kolejnymi magazynami pełnych stringów. Długotrwałe przechowywanie należy do `ArchiveSegmentStore`.
5. Publikujemy paczki descriptorów. Normalna ścieżka bez mutexów, CAS per wiadomość, alokacji, formatowania JSON, regexów, logowania i wywołań systemowych w samym `put`.
6. Stary i nowy websocket tego samego sharda należą do tego samego wątku IngressWorker. Dzięki temu podczas overlapu producent SPSC nadal jest jeden.
7. Rotacja jest uzgadniana **per symbol**, na podstawie identyfikatorów zdarzeń i ciągłości, nie globalnej kolejności wiadomości różnych instrumentów.
8. Dane zaakceptowane są przekazywane downstream na bieżąco. 60 s oznacza granicę logicznego obiektu/okna, a nie moment rozpoczęcia wszystkich kosztownych obliczeń.
9. Linux: kernel TCP + TLS jako baza; najwcześniejszy dostępny timestamp z jawnie określoną jakością i zakresem. DPDK, AF_XDP, io_uring ZC Rx i sprzętowe timestampy są backendami warunkowymi, zależnymi od sprzętu i uprawnień.
10. Cel 100 mln/s end-to-end wymaga osobnej weryfikacji przepustowości transportu, walidacji, kompresji i uploadu. Siedem CPU z całym downstream na CPU 0 nie jest podstawą do gwarancji takiej wydajności.

To są decyzje projektowe, nie twierdzenie, że istnieje jedna biblioteka kolejki najszybsza na każdym CPU i każdym obciążeniu.

## 2. Podstawa analizy i granice wiedzy

Przeanalizowano dostarczone: `main_data_sink.py`, `data_sink_facade.py`, `stream_srv.py`, `client.py`, `data_collector.py`, `queue_pool.py`, `trade_queue.py`, `difference_depth_queue.py`, `archive_worker.py`.

W tym zestawie nie ma implementacji `SharedRingBuffer`, `QueueFlagsPool`, `DataWriter`, `URLFactory`, konfiguracji ani `SnapshotSrv` i `EmergencySender`. Nie przypisujemy im nieudokumentowanych właściwości. W szczególności nie ustalono memory ordering obecnego SRB, rzeczywistej implementacji ZIP/B2 ani pełnego kontraktu flag przełączania. Nie uruchamiano produkcyjnego programu ani benchmarków na docelowej maszynie Vultr.

## 3. Audyt obecnego kodu

| Obszar | Obserwacja w dostarczonym kodzie | Konsekwencja / decyzja |
|---|---|---|
| `DataCollector._send` | Pełny SRB archiwizatora powoduje pętlę ponowień z `sleep(0.1)`. | Collector nie wraca w tym czasie do sześciu wejść. Usuń blokujący forwarding pojedynczych stringów; użyj przekazania segmentów i jawnego limitu backlogu. |
| `DataCollector._forward_to_arch_srb` | Opróżnia całe `queue.queue`, dokleja tekstowe market/type i wywołuje blokujące `_send`. | Jeden gorący strumień może długo wstrzymywać inne. Wprowadź budżety drain w wiadomościach i bajtach. |
| `Client._recv_loop` | Wynik `put_nowait(msg, ts, cid)` jest ignorowany. | Jeżeli SRB sygnalizuje pełność przez `False`, występuje ryzyko cichej utraty. Dokładny kontrakt SRB nie został dostarczony. |
| `StreamService._stream_loop` | `did_ws_switch = False` nadpisuje lokalną zmienną wskazującą wcześniej obiekt z `is_set()`. | To nie jest wyczyszczenie zdarzenia; kolejna rotacja może wywołać `is_set()` na boolu. Zastąp explicit FSM i potwierdzeniami z numerem generacji. |
| Obsługa flag | StreamService ustawia `set_switching_ws_mode`; w pokazanym collectorze brak odczytu flag i wywołania strategii; tq/ddq mają własne zwykłe boole. | W tych plikach protokół sterowania nie jest domknięty. Nie zakładamy, że niepokazany QueueFlagsPool magicznie synchronizuje lokalne obiekty. |
| Trade overlap | Jedna globalna para `last_msg_signs` jest porównywana z bieżącą wiadomością. Brak sprawdzenia, że obie obserwacje pochodzą z różnych źródeł. | Zbieżność jednego instrumentu nie dowodzi zbieżności reszty. Stan i bariera per symbol. |
| Depth overlap | Po każdym wejściu usuwane jest `E`, budowane są deques i zbiory, parsowane są do JSON wszystkie elementy dwóch okien długości N. | Koszt rośnie z liczbą instrumentów i rozmiarem payloadu. Ostatnie N wiadomości nie muszą obejmować N różnych symboli; kolejność różnych symboli na dwóch połączeniach nie jest dobrą barierą. |
| `_E` | tq/ddq budują nowy string przez `msg[:-1] + ...`. | Zachowaj raw JSON i timestamp osobno. Dopisz pole dopiero w writerze, po ustaleniu rzeczywistego końca obiektu JSON. |
| Archiwizator | `_collect` ponownie wykonuje `json.loads` dla symbolu; `_flush` robi `join` całej listy. | Przekaż `instrument_id` z parsera; generuj JSON strumieniowo, nie jako ogromny tymczasowy string. |
| `_flush` | Wywołanie `_flush` następuje synchronicznie w pętli odbierającej archiwizatora. | Co najmniej budowanie JSON zatrzymuje odbiór. Zachowania `save_data` nie znamy bez DataWriter. |
| Odbiór | `max_queue=None`, `max_size=None`. | Brak limitu nie oznacza braku kosztu ani nieograniczonej odporności na przeciążenie. Ustal limity i ścieżkę dla dużych rekordów. |
| Timestamp | `data_received` mierzy czas callbacku, a klient zaokrągla go do us/ms. | To nie jest timestamp fizycznej karty; przechowuj ns oraz źródło. |
| Procesy | Python przypina stream do CPU 12, collector/snapshot/emergency do CPU 6; archiwizator jest tworzony przez collector. | Ta konfiguracja nie odpowiada nowej mapie 0–6. Na Linuxie należy jawnie ustawiać affinity także dla dzieci/wątków, zamiast polegać na dziedziczeniu. |

Dodatkowy warunek protokołu: obecny regex trade oczekuje pola `t`. Spot `@trade` ma taki identyfikator, ale udokumentowane futures `@aggTrade` ma `a`, `f`, `l`. Bez `URLFactory` nie wiadomo, jaki feed jest naprawdę otwierany. Adapter protokołu musi być jawny; nie wolno niezauważalnie zastąpić raw trades agregatami. [S1, S2]

## 4. Matematyka celu wydajnościowego

Poniżej **założenia obliczeniowe**, nie zmierzone rozmiary wiadomości użytkownika. GB/TB są jednostkami dziesiętnymi. Nie uwzględniono narzutu WS, TLS, TCP/IP i Ethernet.

| Średnia wiadomość | 100 mln/s: payload | Minimalna szybkość transportu payloadu | Payload za 60 s |
|---|---:|---:|---:|
| 200 B | 20 GB/s | 160 Gb/s | 1,2 TB |
| 300 B | 30 GB/s | 240 Gb/s | 1,8 TB |
| 1000 B | 100 GB/s | 800 Gb/s | 6 TB |

Dla 300 B i burstu rzeczywiście przychodzącego w 1 ms:
- 4000 wiadomości to 1,2 MB w 1 ms, czyli ekwiwalent 9,6 Gb/s payloadu w tym oknie.
- 20 000 wiadomości to 6 MB w 1 ms, czyli ekwiwalent 48 Gb/s payloadu w tym oknie.

Jeżeli burst jest liczony po `E` giełdy albo po opróżnieniu zalegającego bufora aplikacji, nie jest to automatycznie tempo fizycznego odbioru przez NIC.

Przy hipotetycznych 3 GHz pojedynczy CPU obsługujący wszystkie 100 mln wiadomości/s ma 30 cykli na wiadomość. Każdy z sześciu równomiernie obciążonych klientów ma 180 cykli na wiadomość. Są to całe budżety, a nie koszt pojedynczej instrukcji enqueue. Nierówny rozkład obciążenia pogarsza sytuację najgorętszego klienta.

Descriptor 32 B przy 100 mln/s oznacza 3,2 GB/s zapisanych metadanych; utrzymywanie wszystkich descriptorów przez 60 s oznacza dodatkowe 192 GB, bez payloadów, indeksów i buforów kompresji. Jedna pełna dodatkowa kopia 30 GB/s payloadu oznacza logicznie 30 GB/s odczytu i 30 GB/s zapisu; rzeczywisty ruch DRAM zależy od cache i write allocation.

Jeżeli dane są od razu kompresowane i wysyłane, nie trzeba utrzymywać całej minuty surowego JSON. Nadal trzeba przetworzyć 30 GB/s wejścia. Przy współczynniku kompresji `c = raw_bytes / compressed_bytes` upload potrzebuje średnio około `30/c GB/s`, a nie dowolnie małego pasma.

## 5. Dwie jawne topologie

### 5.1. FIXED-7: dokładnie CPU 0–6

- CPU 1–6: sześć IngressWorker; każdy ma własny TLS/WS state, własny pool i własny placex.
- CPU 0: jeden logiczny konsument wszystkich placex, tq/ddq, stan rotacji, ArchiveSegmentStore, zadania archiwizacji i uploadu, sterowanie, snapshoty oraz praca systemowa nieprzydzielona gdzie indziej.
- Zadania archiwizacji można wykonywać w osobnym wątku przypiętym do 0 lub inkrementalnie w reactorze 0. Nie tworzy to dodatkowej mocy obliczeniowej. Osobny wątek nie może blokować collectora oczekiwaniem w jego hot path.
- Busy-spin collectora na CPU 0 współdzielonym z archiwizatorem jest kompromisem. Nie używać bezwarunkowego SCHED_FIFO, które może zagłodzić archiwizację lub kernel.

To wariant do pomiaru i wdrożenia przy rzeczywistym obciążeniu, **nie topologia gwarantująca 100 mln/s end-to-end**. Przeniesienie ZIP na CPU klienta byłoby złamaniem wymagania wyłączności klienta, a dodatkowy CPU/host byłby zmianą założeń.

### 5.2. SCALE-OUT: cel 100 mln/s traktowany literalnie

- CPU 0 / osobne housekeeping CPU: system i sterowanie.
- CPU 1–6 lub większa liczba: IngressWorkers.
- Dodatkowe CPU: niezależne ValidatorShards, po jednym konsumencie per placex. Ten sam `(market, stream_kind, symbol)` zawsze ma jednego właściciela stanu.
- Dodatkowe CPU/hosty: niezależne kompresory i uploadery, buforowane ograniczonymi kolejkami segmentów.
- Centralny DataCollector staje się koordynatorem metadanych, a nie obowiązkowym punktem przejścia każdego payloadu.
- Liczbę shardów i workerów wyznaczają pomiary: `N >= ceil(required_byte_rate / measured_worker_byte_rate)` z marginesem, osobno dla transportu, walidacji i kompresji.

Nie deklarujemy liczby rdzeni wystarczającej do 100 mln/s bez pomiarów. Przekładanie pozostałych pięciu rdzeni nie przyspieszy jednego przeciążonego połączenia, jeżeli jego TLS/WS owner jest seryjny. Subskrypcje należy dzielić według rzeczywistego msg/s i B/s, nie wyłącznie nazw rynku. Dwa identyczne połączenia tego samego symbolu dostarczają duplikaty, nie darmowe podwojenie użytecznej przepustowości.

## 6. placex — kontrakt i struktura

### 6.1. Porównanie pojęć

IPC opisuje komunikację pomiędzy procesami; SPSC liczbę producentów/konsumentów; ring buffer organizację pamięci. To nie są trzy rozłączne algorytmy. SPSC ring może być IPC w shared memory albo kanałem między wątkami jednego procesu.

Wariant podstawowy: normalny RAM wspólnego procesu. IPC przez shared memory może być podobnie tanie w hot path i nie wymaga syscalla na wiadomość, ale komplikuje adresowanie, zarządzanie życiem danych i restart. Nie ma powodu dodawać go tutaj wyłącznie „dla prędkości”.

Punkt odniesienia: `rigtorp::SPSCQueue<BatchRef>` lub Boost SPSC. Wariant specjalizowany z reserve/commit musi pokonać ten baseline na identycznym workloadzie, a nie tylko na kolejce `int`. Projekt Rigtorpa opisuje padding indeksów, cache'owanie zdalnych indeksów i benchmarki między rdzeniami; nie traktujemy ich jako benchmarków WSS/JSON. [S3, S4]

### 6.2. Kanały i własność

Dla każdego klienta:

```
IngressWorker_i -- ready: SPSC<BatchRef> --> Collector/Validator
IngressWorker_i <-- recycle: SPSC<ReclaimBatch> -- Collector/Validator
```

Tylko jeden podmiot po stronie konsumenta zapisuje `recycle`. Archiwizatory nie zwracają bloków bezpośrednio do tego samego SPSC: przesyłają completion do właściciela stanu pamięci, który agreguje zwroty.

Payload jest zapisany w stabilnym slabie. Collector przenosi do magazynu archiwum odwołania i odpowiedzialność za utrzymanie slaba, a nie kopiuje cały string. To rozdzielenie **logicznych czasów życia**; fizycznie RX i archiwum mogą współdzielić te same strony. Zatem wolna archiwizacja może nadal wyczerpać pool payloadów, nawet gdy sam ring descriptorów jest pusty. Pula ma osobny budżet, rezerwę RX i mierzone limity.

Dopuszczalny wariant porównawczy: jedna kopia zaakceptowanych danych do ciasno upakowanego ArchiveSegment. Może poprawić lokalność i zmniejszyć retencję częściowo użytych slabów kosztem bandwidth. Wybrać po pomiarze, nie zakładać, że dowolny pointer chasing zawsze wygrywa z kopią.

### 6.3. Przykładowe metadane

```cpp
struct MsgRef {
    std::uint64_t rx_epoch_ns;
    std::uint32_t slab_id;
    std::uint32_t offset;
    std::uint32_t length;
    std::uint32_t connection_generation;
    std::uint32_t span_chain_id; // 0: payload ciągły; inaczej lista fragmentów
    std::uint16_t flags;         // typ/zakres timestampa i rodzaj rekordu
    std::uint16_t reserved;
};
static_assert(sizeof(MsgRef) == 32);
```

To szkic layoutu, nie kompletna implementacja. `span_chain_id` wymaga osobnego, prealokowanego storage. Dodatkowe timestampy diagnostyczne można zbierać w próbkowanym sidecarze; dodanie ich do każdego MsgRef zwiększy rzeczywisty rozmiar.

### 6.4. Szybka ścieżka

1. Transport/TLS/WS dostarcza poprawną, kompletną wiadomość do pamięci, której czas życia kontrolujemy.
2. `try_put` wpisuje MsgRef do lokalnej paczki i przesuwa lokalny indeks.
3. Po zebraniu np. 16–64 rekordów albo zakończeniu aktualnego drainu publikuje BatchRef.
4. Niewypełnioną paczkę trzeba opublikować przed przejściem do oczekiwania; nie czekamy w nieskończoność na pełną paczkę.
5. Producent publikuje przez release; konsument odczytuje przez acquire. Bufory nie są nadpisywane przed potwierdzeniem końca ich życia.

Zapis i odczyt indeksów na osobnych liniach cache; zdalne indeksy cache'owane lokalnie; brak CAS i wspólnego atomowego licznika wiadomości. Liczniki statystyczne są per worker. Padding dotyczy gorących metadanych współdzielonych, nie bezmyślnie każdego rekordu.

Przy paczce 64 i 100 mln/s liczba publikacji paczek wynosi około 1,5625 mln/s łącznie. Nie znika koszt utworzenia 100 mln MsgRef ani przetworzenia payloadów.

„Kilka cykli” może dotyczyć zamortyzowanych lokalnych zapisów descriptorów. Nie oznacza czasu TCP+TLS+WS, timestampingu ani latencji widoczności na drugim rdzeniu. Te wielkości trzeba zmierzyć oddzielnie.

### 6.5. Fragmentacja i zamykanie bloków

Nie zakładamy, że jeden odczyt gniazda = jeden rekord TLS = jedna ramka WS = jedna wiadomość JSON. Wiadomości mogą przecinać granice bloków, a pojedynczy odczyt zawierać wiele wiadomości. [S5]

Fast path to widok na ciągły payload. General path to lista spanów lub kontrolowana kopia do osobnego bufora reassembly. Zachować obsługę fragmentacji, ping/pong, close, błędów TLS i limitów wiadomości. Ilość kopiowania należy policzyć; samo wywołanie `SSL_read_ex` do własnego bufora nie dowodzi zero-copy od NIC.

Producent może mieć otwarty slab; zapisuje tylko nieopublikowaną część. Opublikowane zakresy są niemutowalne. Seal-markers / liczniki zakresów określają, kiedy nie pojawią się już kolejne odwołania. Recykling następuje dopiero po zakończeniu wszystkich odczytów, w tym archiwizacji. Bez atomowego `shared_ptr` per wiadomość.

## 7. Collector, TQ i DDQ

Collector pobiera paczki round-robin z budżetem na wiadomości **i bajty**. Po osiągnięciu budżetu przechodzi do następnego kanału. Opróżnianie gorącej kolejki „do zera” bez limitu jest ryzykiem głodzenia innych źródeł.

Parsowane są tylko metadane potrzebne do routingu i kontroli: symbol / stream kind / identyfikator trade lub zakresy depth. Nie tworzymy DOM, nie konwertujemy cen na double, nie serializujemy payloadu ponownie. `instrument_id` jest małym indeksem do tablicy stanów. Nieznany symbol nie może przypadkiem zostać zaakceptowany z powodu kolizji hash.

Baseline parsera: simdjson On-Demand z ponownym użyciem parsera i poprawnym paddingiem. Alternatywa: wyspecjalizowany, bounds-checked parser pól danego schematu, z testami różnicowymi i fallbackiem na zmianę schematu. Ograniczone odczytanie pól nie oznacza automatycznie braku wstępnego skanowania całego JSON przez bibliotekę. [S6, S7]

TQ/DDQ przechowują: aktywną generację per symbol, ostatni zaakceptowany ID/range, ograniczony bufor kandydata na okres overlapu, stan luki i barierę przełączenia. Duże accepted payloads należą do ArchiveSegmentStore, nie do dodatkowego deque stringów.

## 8. Rotacja websocketów bez globalnego porównywania stringów

### 8.1. Maszyna stanów

```
ACTIVE(g) → WARMING(g+1) → OVERLAP → CUTOVER_PER_SYMBOL
          → DRAIN_OLD → ACTIVE(g+1)
```

Nowe połączenie uruchamiamy z wyprzedzeniem względem limitu żywotności, z zapasem na handshake i synchronizację. Spot dokumentuje limit 24 h oraz ping i zdarzenie serverShutdown; trzeba obsługiwać także niespodziewany reconnect. [S1]

Wiek połączenia i timeouty mierzymy zegarem monotonicznym, nie `CLOCK_REALTIME`. Generacja rośnie dla każdego nowego połączenia TCP/WS, także nieplanowanego reconnectu. Nie wracamy naprzemiennie do boolowego cid bez rozróżnienia sesji. Subskrypcje mają wersję; zmiana zestawu instrumentów podczas overlapu nie może zmienić znaczenia oczekiwanego barrieru bez aktualizacji FSM.

W trakcie overlapu stary i nowy socket obsługuje ten sam owner-thread. Dwa niezależne wątki zapisujące do tego samego SPSC złamałyby jego kontrakt.

### 8.2. Trade

Dla raw Spot trade klucz to `(market, symbol, t)`. Dla feedu aggTrade kluczem jest odpowiedni aggregate ID `a`, z zachowaniem znaczenia `f/l`; nie zastępujemy jednego feedu drugim w celu poprawienia liczb throughputu. [S1, S2]

Stare źródło pozostaje autorytatywne, dopóki nie ma dowodu ciągłego pokrycia na nowym. Kandydat przechowuje ograniczony ogon własnych wiadomości. Gdy rozpoznano wspólny punkt i cały potrzebny dalszy ciąg, ustalamy barrier dla konkretnego symbolu, odrzucamy jego duplikaty i przekazujemy dalszy ciąg dokładnie raz. Przy kandydacie pozostającym w tyle potrzebna jest jawna procedura zatrzymania przesuwania barrieru / buforowania starego ogona; nie wolno tylko bez końca gonić stale przesuwanego watermarku ani wyrzucać niezaakceptowanych jeszcze nowych wiadomości.

Nie zakładamy bez weryfikacji, że każda rodzina feedu gwarantuje identyczne `id+1`. Sprawdzamy kolejność, tożsamość feedu i odpowiedni kontrakt. Ten sam ID z różną istotną treścią jest konfliktem danych, nie automatycznym duplikatem.

### 8.3. Depth

Spot: relacja `U/u` z ostatnim zaakceptowanym update ID; zakres musi obejmować oczekiwany następny update, duplikaty / stare zakresy są rozpoznawane, `U > last_u + 1` oznacza lukę. Futures: oprócz `U/u` dokumentowana jest ciągłość `pu == previous_u`. Te reguły są różne; adaptery rynku muszą to odzwierciedlać. [S1, S8, S9]

Reguły rekonstrukcji orderbooka nie są dowodem byte-for-byte równoważności archiwów wiadomości. Dwa połączenia mogą grupować aktualizacje inaczej. Nie emitujemy bezmyślnie unii obu strumieni i nie traktujemy większego `u` jako dowodu braku luki. Utrzymujemy jedno źródło autorytatywne per symbol i jawny punkt przełączenia. Jeżeli wymagane jest zachowanie identycznych granic zdarzeń, trzeba znaleźć wspólną granicę / potwierdzić treść albo odnotować niepewność. Hash payloadu jest filtrem; przy wymaganiu ścisłej równości potrzebne jest rozstrzygnięcie kolizji.

Snapshot pozwala zainicjalizować lub odtworzyć stan książki, ale nie odtwarza wszystkich utraconych historycznych wiadomości. Przy luce archiwum powinno ją oznaczać, nie udawać kompletności.

### 8.4. Zakończenie i przypadki brzegowe

Stary socket zamykamy dopiero po potwierdzeniu wszystkich objętych subskrypcją symboli albo zastosowaniu jawnej polityki timeoutu. Milczący instrument może nie dostarczyć wspólnego eventu w wymaganym czasie; sam ACK subskrypcji nie jest historycznym watermarkiem. Potrzebny deadline, status niepotwierdzonych symboli i procedura recovery.

Uwzględnić: stary socket zrywa połączenie w trakcie overlapu, kandydat zrywa połączenie, backlog starej generacji dociera po commit, symbol zostaje usunięty, dodany lub ma inne schema, timeout handshake i odrzucenie subskrypcji. Przełączanie i ACK sterowania muszą być powiązane z generacją; stan starej rotacji nie może potwierdzić nowej.

## 9. Archiwizacja, 60 sekund i Backblaze

`ArchiveSegmentStore` grupuje zaakceptowane MsgRef / payload slices per `(market, stream_kind, instrument_id, window_id)`. Segment ma limit bajtów i liczby rekordów oraz powiązanie z logicznym oknem czasowym. Można zamykać części wcześniej niż po 60 s, zachowując manifest wspólnego okna; jeżeli wymagany jest dokładnie jeden obiekt na minutę, kompresja i multipart mogą działać w trakcie jego tworzenia.

Writer emituje JSON inkrementalnie: `[`, kolejne raw objects i przecinki, `]`. `_E` dopisuje w ostatnim tokenie obiektu, nie przez założenie, że ostatni bajt dowolnego stringa jest zawsze `}`. Jednostki `_E` muszą być kompatybilne z obecnym formatem lub jawnie zmienione w wersji schematu. Wewnątrz programu przechowujemy ns.

ZIP jest kontenerem, a nie nazwą jednego algorytmu. Wariant kompatybilny: ZIP/ZIP64 + DEFLATE, np. streaming zlib-ng. `libdeflate` jest kandydatem dla niezależnych zamkniętych buforów/entries; jego API nie zapewnia streamingu i nie powinno być przedstawiane jako bezpośredni zamiennik streamingowego writera. Zstd/LZ4 wymagają zmiany formatu/kompatybilności, dlatego nie są cichym zastępstwem ZIP. [S10, S11]

ZIP z metodą STORE (bez kompresji) może służyć jako dodatkowy wariant pomiaru kosztu kompresji; zwiększa wymagany upload i nie jest automatycznie najszybszym wariantem end-to-end.

Nie zakładamy, że dowolne niezależnie skompresowane fragmenty DEFLATE można po prostu skleić w jedną poprawną entry ZIP. Równoległość uzyskujemy przez niezależne entries/obiekty albo bibliotekę realizującą właściwy format.

Backblaze obsługuje multipart / large files i równoległe części. Wielkość części, liczba równoległych uploadów i obiektów mają jawny budżet pamięci; retry nie może blokować RX. Nie utrzymujemy bloków do ponowienia tylko we wskaźniku na już zwróconą pamięć. [S12, S13]

Rozróżniamy stany: ACCEPTED_IN_RAM, ENCODED_IN_RAM, UPLOADED_PART, COMMITTED_OBJECT. Dopiero potwierdzone ukończenie obiektu jest docelowym punktem trwałości archiwum. Po kompresji surowe slaby mogą być odzyskane, jeżeli do retry pozostaje kompletna reprezentacja skompresowana. Skonsolidowany completion do właściciela poolu kończy życie oryginalnych odwołań.

Przy RAM-only skończona pamięć nie zapewnia bezstratności podczas dowolnie długiej awarii B2 ani utraty zasilania całej maszyny. Potrzebny limit outage/backlog, backpressure, dodatkowy trwały spool lub replikacja. Projekt nie deklaruje niemożliwej gwarancji „zawsze accept, nigdy block/drop, skończony RAM”.

## 10. Timestamping na Linuxie

### 10.1. Rozróżniane pomiary

- `NIC_RX`: sprzętowy timestamp w fizycznej karcie, jeżeli NIC/driver/hypervisor naprawdę go udostępniają.
- `KERNEL_RX`: timestamp po stronie stosu odbiorczego kernela gościa, wcześniejszy niż opóźniony callback aplikacji, ale nie fizyczny czas wejścia do hosta.
- `USER_RX`: czas odbioru chunku w user space.
- `WS_COMPLETE`: kompletna wiadomość dostępna po TLS/WS; inne znaczenie niż pierwszy bajt.

Przechowujemy źródło, zakres (packet/chunk/TLS-record/message) i ewentualną informację o przybliżeniu. Dla opóźnień wewnętrznych używamy monotonicznego czasu; epoch służy do korelacji między systemami. `_E-E` zawiera również różnicę zegarów i znaczenie giełdowego `E`, więc nie jest automatycznie czystym opóźnieniem sieci.

### 10.2. Backend bazowy

`recvmsg` z `SO_TIMESTAMPING_NEW` i software RX/reporting, po sprawdzeniu działania na danym kernelu; fallback do odpowiednio opisanej ścieżki użytkownika. Kernel dokumentuje RX_SOFTWARE tuż po przekazaniu pakietu przez driver do stosu. [S14]

W WSS nie wystarczy włączyć opcję socketu i później wywoływać `SSL_read`. Metadane trzeba przejąć przed TLS, np. własnym BIO/transportem, i utrzymać pochodzenie odczytanych zakresów. Samo własne BIO nie zapewnia jeszcze mapowania encrypted bytes → TLS records → fragmented WS messages. [S5]

Socket timestamps nie gwarantują jednego dokładnego czasu każdego JSON. `SO_TIMESTAMPNS` opisuje ostatni pakiet przekazany w wywołaniu; TCP, GRO, TLS i WS zmieniają grupowanie. Nie można odtworzyć metadanych, których interfejs odbioru już nie dostarczył. Gdy dostępny jest tylko chunk/record timestamp, raportujemy to wprost. [S15]

Sprzętowy zegar NIC wymaga synchronizacji / przeliczenia na epoch; surowy PHC nie jest automatycznie `CLOCK_REALTIME`. `RDTSC` również nie jest epoch i nie rozwiązuje timestampingu przed odebraniem pakietu. Zwykłe `clock_gettime` może korzystać z vDSO; koszt i zachowanie w VM trzeba zmierzyć. [S14, S16]

### 10.3. Tryb maksymalnej dokładności

Gdy bezwzględnie wymagany jest timestamp pierwszego lub ostatniego pakietu składającego się na konkretną wiadomość, potrzebna jest kontrola packet provenance / TCP reassembly / TLS record mapping oraz odpowiedni dostęp do timestampów. Może to wymagać instrumentacji kernela lub specjalistycznego stosu odbiorczego i sprzętu. Należy osobno zmierzyć koszt takiej precyzji; nie obiecywać jednocześnie jej pełnej realizacji oraz niezmienionej maksymalnej przepustowości.

## 11. Linux, VM i kernel bypass

### 11.1. Co sprawdzić przed zmianami

Skrypt `inspect_linux.sh` zbiera wyłącznie informacje. Potrzebne: topologia CPU/SMT/NUMA, model i ISA, driver vNIC, liczba RX/TX queues, RSS, dostępność timestampingu, offloady, IRQ/softirq, wersja kernela, metryki steal i rzeczywiste limity sieci planu. Brak konkretnego modelu VM i outputu tych narzędzi uniemożliwia potwierdzenie sprzętowych możliwości.

Vultr dokumentuje dedicated vCPU w Optimized Cloud Compute; to nie jest samo w sobie dowód dostępu do fizycznego NIC, VFIO, PHC ani izolacji całego fizycznego rdzenia wraz z jego siblingiem SMT. Nie przenosimy parametrów VX1/Bare Metal na wybrany plan Optimized. [S17]

### 11.2. Standardowy TCP — pierwszy backend

Własny owner-thread, nonblocking TCP/TLS, prealokowane bufory i drain wielu dostępnych wiadomości. epoll jako baza; io_uring jako mierzone alternatywne API, nie zakładane lekarstwo na sześć gniazd. Nie czekamy na kernelową gotowość, jeśli OpenSSL ma już plaintext w swoim buforze; obsługujemy WANT_READ i WANT_WRITE. [S5]

Affinity przypina wątek, lecz nie usuwa IRQ, softirq, scheduler activity, page faults ani interwencji hypervisora. CPU ID nie dowodzi osobnego rdzenia fizycznego. Izolacja wymaga cpusetów/affinity pozostałych zadań, IRQ steering, rozsądnego housekeeping oraz ewentualnie nohz_full/RCU-offload. Parametry dobieramy do kernela, a nie kopiujemy ślepo. [S18, S19]

Przepchnięcie całego RX processing na CPU 0 i jednoczesne żądanie obsługi tam 100 mln eventów/s, ZIP i uploadu kumuluje bottleneck. Dopuszczenie lokalnej pracy sieciowej klienta na jego CPU albo dodatkowe CPU sieciowe jest świadomym kompromisem z literalnym „zero kernela na rdzeniu klienta”.

### 11.3. Burst i NAPI

20 000 wiadomości WS nie oznacza 20 000 pakietów. Weryfikujemy zarówno msg/s, jak i B/s, packets/s, socket occupancy, softnet drops, NIC drops i retransmisje. TCP może odzyskać utracony pakiet kosztem opóźnienia; to nie czyni archiwum automatycznie odpornym na rozłączenie lub przepełnienie aplikacji.

Dobieramy RSS / RX queues / IRQ affinity do topologii. RSS rozdziela flow; nie równolegli automatycznie jednego połączenia TCP na sześć rdzeni. Rozmiary ringów NIC, socket receive buffer i backlog mają odzwierciedlać BDP oraz tolerowane przerwy w obsłudze. Zwiększenie bufora jedynie opóźnia przepełnienie, jeżeli średnio consumer jest wolniejszy od producer. [S20]

Nie wyłączamy automatycznie GRO/TSO: interesuje nas throughput, a redukcja liczby obsługiwanych pakietów może być korzystna. Timestamping i tail latency mogą wymagać innego kompromisu. `SO_BUSY_POLL` / prefer-busy-poll testujemy wyłącznie ze wspieranym sterownikiem. epoll-based NAPI busy-poll ma wymagania wobec NAPI ID; dwa sockety old/new nie muszą trafiać do tej samej kolejki. [S21]

### 11.4. DPDK / AF_XDP / io_uring ZC Rx

DPDK nie jest „wczytaniem karty do RAM”. Jest sposobem obsługi dataplane z PMD i kontrolą buforów/queue. Obsługuje również virtio, zatem VM nie wyklucza go z definicji. Nie usuwa jednak hypervisora ani automatycznie nie udostępnia fizycznego sprzętowego timestampa. W zależności od drivera potrzebne są odpowiednie urządzenia, mapowania i uprawnienia; część ścieżek używa VFIO. [S22, S23]

AF_XDP/DPDK przekazują pakiety, a nie gotowe TLS/WebSocket. Potrzebny jest zgodny stos TCP, reassembly, retransmission handling i TLS/WS albo integracja z odpowiednią istniejącą implementacją. Przejęcie pakietów do XSK nie jest transparentnym przyspieszeniem istniejącego socketu OpenSSL. [S24]

io_uring ZC Rx zachowuje przetwarzanie nagłówków przez kernel TCP i eliminuje określoną kopię RX, ale wymaga wsparcia drivera/NIC, m.in. header-data split i flow steering. Nie zakładamy tych funkcji na publicznej VM. kTLS również nie gwarantuje sprzętowego offloadu ani braku kopiowania. [S25, S26]

Decyzja: start od zoptymalizowanego kernel TCP; odrębny eksperyment backendu bypass dopiero po pomiarze, który wykaże problem w stosie odbiorczym i potwierdzi dostępne funkcje. Nie traktujemy opublikowanego benchmarku DPDK packets/s jako benchmarku zdalnych WSS/JSON messages/s.

## 12. Optymalizacje C++

- Prealokacja i pre-fault pamięci; NUMA-aware placement; opcjonalne ogromne strony po pomiarze. Mlock tylko z poprawnym budżetem i obsługą błędu, nie nadcommit całej VM.
- Contiguous metadata, internowane instrument IDs, osobne ścieżki normalna/overlap, ograniczenie wirtualnych wywołań w hot path, batch processing i per-worker counters.
- SIMD dla skanowania / walidacji JSON i bibliotek kompresji; nie zakładamy, że szersze SIMD zawsze przyspiesza każdy mały rekord. Prefetch i non-temporal stores tylko w wariantach eksperymentalnych; odczytywane zaraz dane mogą korzystać z cache.
- GCC / Clang: porównanie `-O2` oraz `-O3`, LTO i PGO na reprezentatywnym ruchu. `-march=native` wyłącznie dla kontrolowanego CPU/build-host albo z poprawnym dispatch. Dla przenoszalnych VM jawny baseline ISA.
- AMD AOCC / Intel oneAPI mogą być dodatkowymi kandydatami, ale nazwa producenta kompilatora nie rozstrzyga wyniku. Nie podajemy niezweryfikowanej przewagi procentowej.
- Bez `-ffast-math` jako magicznej recepty, bez wyłączania TLS verification i bez undefined behavior. Ręczny unrolling może zwiększyć kod i pogorszyć wynik; GCC dokumentuje, że nie zawsze jest szybszy. [S27]
- Windows smoke test: ten sam parser, FIFO/rotacja, writer i testy odtwarzania; osobny adapter sockets/time/affinity. Backend Linux-specific musi być warunkowy. Wynik Windows nie jest benchmarkiem Linuksa.

### 12.1. Eksperyment zmiany feedu: Spot SBE

Binance udostępnia Spot SBE z raw trades i diff depth; dostęp wymaga klucza Ed25519. To kandydat do osobnego benchmarku wejścia binarnego, nie automatyczne zastępstwo surowego JSON wszystkich trzech rynków. SBE depth ma inny harmonogram aktualizacji niż pokazany JSON `@depth@100ms`, więc nie wolno zakładać identycznych granic wiadomości. Gdy archiwum ma zawierać JSON, koszt jego wytworzenia przenosi się downstream. Liczbę zdarzeń należy mierzyć oddzielnie od liczby ramek/wiadomości transportowych. [S28]

## 13. Rozmiary i polityka przepełnienia

Dla kanału należy mierzyć narastający napływ i odpływ w **bajtach** oraz liczbie descriptorów:

```
required_backlog = max_t(arrivals(t) - departures(t))
```

Przy uproszczonym burście:

```
extra_payload ≈ max(0, burst_byte_rate - service_byte_rate) * burst_duration
              + normal_byte_rate * consumer_pause
```

Do tego dochodzą overlap, reassembly, TLS buffers, zaakceptowane dane czekające na kompresję, skompresowane części do upload/retry i margines. Nie wolno mnożyć szczytu 1 ms przez 60 s i przedstawiać wyniku jako pamięci koniecznej dla burstu trwającego tylko 1 ms.

Konfiguracyjny start do sweepu, nie gwarancja: batch 16/32/64, strony 64/128/256 KiB, osobny limit wielkich wiadomości, capacity descriptorów i payloadów mierzone niezależnie. Dobór liczb po poznaniu rozkładu długości i obciążenia każdego z sześciu wejść.

Przy pełnym kanale `try_put` zwraca błąd natychmiast, a caller nadal odpowiada za dane. System ma reserve/emergency policy i licznik overrun; nie nadpisuje nieskonsumowanych slotów i nie wyrzuca danych po cichu. TCP backpressure jest ograniczoną opcją, nie gwarancją zachowania giełdowej historii. Po wyczerpaniu całego budżetu system musi blokować, odrzucać z jawną luką, przełączyć na dodatkowy storage lub zatrzymać stream. Należy wybrać to świadomie.

## 14. Plan pomiarów i kryteria akceptacji

### Etapy

1. **Poprawność i replay:** parsery oraz TQ/DDQ/FSM zgodne z oczekiwaną historią. Osobny oracle; nie powielać logicznych błędów Python tylko dlatego, że jest istniejącą implementacją.
2. **placex-only:** dwa rzeczywiste przypięte wątki, autentyczne rozmiary descriptorów/payloadów, producent i konsument na docelowej topologii. Mierzyć zarówno koszt powrotu `put`, jak i czas widoczności. Konsument musi rzeczywiście czytać payload.
3. **Collector-only:** sześć generatorów, nierówny load, normal path i overlap. Raportować msg/s oraz B/s.
4. **Transport:** lokalny kontrolowany generator WSS / replay, poza CPU testowanego sinka; potem rzeczywisty feed. Włączyć TLS, WS fragmentation, ping, kontrolę certyfikatów i timestamping.
5. **End-to-end:** JSON → rzeczywisty ZIP → rzeczywisty lub jawnie oznaczony testowy endpoint B2. Testować steady state, granice okien oraz retry.

### Scenariusze

Burst 4000 i 20 000 wiadomości w 1 ms; dłuższe serie burstów; stopniowy sweep do 100 mln/s w benchmarku pamięciowym, o ile generator jest w stanie ten ruch wytworzyć. Przestoje collectora 0,1/1/10/100 ms; przeciążenie jednego sharda; wolny uploader; awaria kompresora; utrata socketu podczas overlapu; milczący symbol; zmiana subskrypcji; duża wiadomość; niespójne IDs; fragmentacja przez granice TLS/slab/WS; shutdown z backlogiem.

### Raport

Wersje binarek, CPU/model/SMT/NUMA, kernel/driver, compiler flags, zegary, ustawienia affinity, liczba i rozmiary komunikatów, miks rynku, msg/s/B/s/packets/s, p50/p99/p99.9/p99.99 opóźnień, CPU cycles/instructions/cache misses, steal, queue high-water marks, peak RAM, liczba drop/gap/duplicate/conflict, compressed/raw ratio, durable objects/s i B/s.

Zerowa alokacja w normalnym `put`, zerowe ciche dropy, zachowana kolejność i brak duplikacji zaakceptowanych eventów, kontrolowana reakcja na lukę oraz poprawny powrót pamięci do poolu są wymaganiami, a nie dodatkami do benchmarku. Sanitizery/fuzzing i pomiary release to osobne konfiguracje. Test powtarzający w kółko jeden cache-hot JSON z doskonałą kompresją nie reprezentuje workloadu produkcyjnego.

## 15. Kolejność wdrożenia

1. Domknięcie kontraktów feedów, timestampów, pełności kolejki i poprawności rotacji.
2. C++ MsgRef / slabs / SPSC batch / reclaim + testy konkurencji i lifetime.
3. Metadata parser i per-symbol TQ/DDQ; replay i scenariusze awaryjne.
4. Kernel TCP/TLS/WS owner-thread z kontrolą kopiowania i timestamp provenance.
5. Streaming writer ZIP i bounded B2 pipeline; manifest oraz retry.
6. Pomiar FIXED-7; usunięcie faktycznego bottlenecku. Jeśli cel pozostaje literalnie 100 mln/s end-to-end, przejście na SCALE-OUT.
7. Dopiero potem eksperymenty io_uring / kTLS / bypass / compiler / SIMD zgodnie z profilem.

## Źródła zewnętrzne — dokumentacja pierwotna

Weryfikacja: 25.10.2026. Strony „latest/master” mogą się zmieniać; konkretne wersje bibliotek/kernel trzeba przypiąć na etapie implementacji.

[S1] Binance Spot WebSocket Streams: https://github.com/binance/binance-spot-api-docs/blob/master/web-socket-streams.md

[S2] Binance USD-M futures aggregate trades: https://developers.binance.com/en/docs/catalog/core-trading-derivatives-trading-usd-s-m-futures/api/ws-streams/market

[S3] Rigtorp SPSCQueue, implementation and benchmark scope: https://github.com/rigtorp/SPSCQueue

[S4] Boost SPSC: https://www.boost.org/doc/libs/1_78_0/doc/html/boost/lockfree/spsc_queue.html

[S5] OpenSSL SSL_read: https://docs.openssl.org/3.6/man3/SSL_read/

[S6] simdjson basics: https://github.com/simdjson/simdjson/blob/master/doc/basics.md

[S7] simdjson performance: https://github.com/simdjson/simdjson/blob/master/doc/performance.md

[S8] Binance USD-M orderbook continuity: https://developers.binance.com/en/docs/products/derivatives-trading-usds-futures/websocket-market-streams/How-to-manage-a-local-order-book-correctly

[S9] Binance COIN-M orderbook continuity: https://developers.binance.com/en/docs/products/derivatives-trading-coin-futures/websocket-market-streams/How-to-manage-a-local-order-book-correctly

[S10] zlib-ng: https://github.com/zlib-ng/zlib-ng

[S11] libdeflate, no streaming API: https://github.com/ebiggers/libdeflate

[S12] Backblaze large files: https://www.backblaze.com/docs/cloud-storage-large-files

[S13] Backblaze S3-compatible API: https://www.backblaze.com/docs/cloud-storage-call-the-s3-compatible-api

[S14] Linux kernel timestamping: https://docs.kernel.org/networking/timestamping.html

[S15] Linux socket(7): https://man7.org/linux/man-pages/man7/socket.7.html

[S16] Linux vDSO: https://man7.org/linux/man-pages/man7/vdso.7.html

[S17] Vultr Optimized Cloud Compute: https://docs.vultr.com/product-overviews/optimized-cloud-compute

[S18] Linux CPU isolation: https://docs.kernel.org/admin-guide/cpu-isolation.html

[S19] Linux sched_setaffinity(2): https://man7.org/linux/man-pages/man2/sched_setaffinity.2.html

[S20] Linux network scaling: https://docs.kernel.org/networking/scaling.html

[S21] Linux NAPI / busy polling: https://docs.kernel.org/networking/napi.html

[S22] DPDK Linux drivers: https://doc.dpdk.org/guides/linux_gsg/linux_drivers.html

[S23] DPDK virtio: https://doc.dpdk.org/guides/nics/virtio.html

[S24] Linux AF_XDP: https://docs.kernel.org/networking/af_xdp.html

[S25] io_uring zero-copy receive: https://docs.kernel.org/networking/iou-zcrx.html

[S26] Kernel TLS: https://docs.kernel.org/networking/tls.html

[S27] GCC optimization options: https://gcc.gnu.org/onlinedocs/gcc/Optimize-Options.html

[S28] Binance Spot SBE market streams: https://github.com/binance/binance-spot-api-docs/blob/master/sbe-market-data-streams.md
