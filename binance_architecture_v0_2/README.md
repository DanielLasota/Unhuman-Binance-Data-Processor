# Binance Data Sink v0.2 — architektura do dalszych iteracji

Status: propozycja, nie implementacja produkcyjna ani pomiar osiągniętej przepustowości.

Otwórz `architecture.html` w przeglądarce. Widok działa offline i ma cztery zakładki:
FIXED-7, wariant skalowany, kontrakt placex, rotacja/timestamping.

`DECISIONS.md` zawiera analizę dostarczonego kodu, decyzje architektoniczne, warunki poprawności,
obliczenia przepustowości, plan benchmarków i dokumentację źródłową.

`architecture_fixed7.mmd` i `architecture_scaleout.mmd` to edytowalne diagramy Mermaid.
`architecture_model.json` zawiera podstawowe decyzje i mapę shardów w postaci strukturalnej.
`build_view.py` regeneruje JSON, Mermaid i HTML bez zależności zewnętrznych (Python 3).
Zmiany opisowych decyzji w `DECISIONS.md` wymagają oddzielnej redakcji.

`inspect_linux.sh` tylko odczytuje konfigurację. Nie zmienia kernela, sysctl, kart sieciowych,
przypięcia CPU ani IRQ. Część poleceń może wymagać zainstalowanych narzędzi lub uprawnień.
Przykład: `bash inspect_linux.sh eth0 > inventory.txt 2>&1`.
Raport może zawierać adresy IP; sprawdź go przed udostępnieniem.

`source_manifest.json` zawiera nazwy i SHA-256 dziewięciu analizowanych plików Python.
Pliki źródłowe użytkownika nie zostały zmodyfikowane.

FIXED-7 świadomie pokazuje cały downstream na CPU 0. SCALE-OUT wymaga dodatkowych CPU/hostów.
Żaden wariant nie deklaruje osiągnięcia 100 mln wiadomości/s bez testu end-to-end.
