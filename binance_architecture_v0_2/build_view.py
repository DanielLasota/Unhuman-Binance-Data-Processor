#!/usr/bin/env python3
"""Regenerate v0.2 Mermaid sources and the offline HTML architecture view."""
from pathlib import Path
import html
import json

ROOT = Path(__file__).resolve().parent
lanes = [
    {'i': 1, 'market': 'SPOT', 'kind': 'trade', 'filter': 'TQ', 'style': 'trade'},
    {'i': 2, 'market': 'USD-M', 'kind': 'trade-feed', 'filter': 'TQ', 'style': 'trade'},
    {'i': 3, 'market': 'COIN-M', 'kind': 'trade-feed', 'filter': 'TQ', 'style': 'trade'},
    {'i': 4, 'market': 'SPOT', 'kind': 'diff depth', 'filter': 'DDQ', 'style': 'depth'},
    {'i': 5, 'market': 'USD-M', 'kind': 'diff depth', 'filter': 'DDQ', 'style': 'depth'},
    {'i': 6, 'market': 'COIN-M', 'kind': 'diff depth', 'filter': 'DDQ', 'style': 'depth'},
]
model = {
    'version': '0.2', 'date': '2026-10-25', 'status': 'proposal_not_benchmarked',
    'primary_design_document': 'DECISIONS.md',
    'cpu_assignment_status': 'proposed_mapping_not_verified_physical_core_topology',
    'lanes': lanes,
    'placex': {
        'role': 'bounded_transport_not_archive',
        'ready': 'SPSC<BatchRef>', 'recycle': 'SPSC<ReclaimBatch>',
        'payload': 'preallocated_stable_slabs',
        'producer': 'one_IngressWorker_per_lane_even_during_old_new_overlap',
        'consumer_fixed7': 'one_Collector_on_CPU0',
        'consumer_scaleout': 'one_ValidatorShard_per_lane_on_additional_CPU',
        'put': 'descriptor_only_if_payload_already_has_valid_owned_lifetime',
        'initial_batch_sweep': [16, 32, 64],
        'memory_reclamation': 'collector_aggregates_archive_completions_then_returns_pages',
        'full_policy': 'explicit_failure_no_silent_overwrite_or_drop',
    },
    'fixed7': {
        'cpu0': ['system', 'collector', 'TQ_DDQ_states', 'control', 'archive', 'upload', 'snapshot_retry'],
        'cpu1_6': ['one_IngressWorker_each'],
        'throughput_guarantee': None,
        'limitation': 'all_downstream_and_housekeeping_share_CPU0',
    },
    'scaleout': {
        'requires_changed_constraints': True,
        'changes': ['dedicated_validation_CPUs', 'dedicated_archive_upload_CPUs_or_hosts', 'no_global_per_message_collector'],
        'throughput_guarantee': None,
    },
    'storage': {
        'TQ_DDQ': 'per_instrument_FSM_and_bounded_overlap_buffer',
        'accepted': 'ArchiveSegmentStore',
        'payload_ownership': 'slabs_may_be_retained_zero_copy_until_encoded',
        'window': '60s_logical_window_with_incremental_processing',
        'durability': 'committed_B2_object_not_merely_enqueued_in_RAM',
    },
    'timestamps': {
        'unit_internal': 'epoch_ns', 'always_tag_source_and_scope': True,
        'baseline': 'verified_kernel_RX_timestamp_via_recvmsg_transport_instrumentation',
        'fallback': 'explicitly_labelled_userspace_timestamp',
        'hardware': 'requires_actual_driver_NIC_VM_support_and_clock_conversion',
    },
}
(ROOT / 'architecture_model.json').write_text(json.dumps(model, ensure_ascii=False, indent=2) + '\n', encoding='utf-8')

styles = '''
    classDef rx fill:#12394b,stroke:#69d6f2,color:#eef8fc;
    classDef channel fill:#253b3a,stroke:#83d9b3,color:#eef8fc;
    classDef state fill:#30254b,stroke:#b5a0f4,color:#eef8fc;
    classDef storage fill:#373323,stroke:#dec681,color:#eef8fc;
    classDef warning fill:#482b29,stroke:#f4a486,color:#fff1eb;
'''
fixed = ['%% v0.2 proposal. FIXED-7: all downstream work shares CPU0; no 100M/s guarantee.', 'flowchart TB',
         '    B["Binance WSS — feed adapters"]']
for lane in lanes:
    i = lane['i']
    fixed += [f'    subgraph CPU{i}["CPU {i} — proposed {lane["market"]} / {lane["kind"]}"]',
              f'        C{i}["IngressWorker {i}<br/>old + new sockets on SAME thread<br/>TLS / WS / stable payload slabs"]',
              '    end', f'    P{i}["placex {i}<br/>SPSC BatchRef — transport only"]',
              f'    B --> C{i}', f'    C{i} --> P{i}']
fixed += ['    subgraph CPU0["CPU 0 — SHARED DOWNSTREAM + SYSTEM"]',
          '        DC["Collector<br/>bounded batch drain + metadata parser"]']
for lane in lanes:
    fixed += [f'        Q{lane["i"]}["{lane["filter"]} {lane["market"]}<br/>per-symbol state / generation / continuity"]',
              f'        DC --> Q{lane["i"]}']
fixed += ['        STORE["ArchiveSegmentStore<br/>accepted refs + retained slab ownership"]',
          '        ARCH["JSON writer → ZIP/ZIP64<br/>incremental work; 60 s logical window"]',
          '        UP["B2 uploader + bounded retry<br/>archive tasks also on CPU 0"]',
          '        CTRL["StreamSupervisor / Snapshot coordinator<br/>system and network work compete for CPU 0"]',
          '        STORE --> ARCH --> UP', '        CTRL -. control .-> DC', '    end',
          '    OUT["Backblaze B2 — committed objects"]', '    UP --> OUT',
          '    WARN["FIXED-7 is a constrained baseline<br/>NOT a demonstrated 100M messages/s pipeline"]',
          '    CPU0 -.-> WARN']
for lane in lanes:
    i = lane['i']
    fixed += [f'    P{i} --> DC', f'    Q{i} --> STORE',
              f'    DC -. "recycle pages after downstream completion" .-> C{i}']
fixed += [styles, '    class ' + ','.join(f'C{x["i"]}' for x in lanes) + ' rx;',
          '    class ' + ','.join(f'P{x["i"]}' for x in lanes) + ' channel;',
          '    class ' + ','.join(f'Q{x["i"]}' for x in lanes) + ',DC state;',
          '    class STORE,ARCH,UP storage;', '    class WARN warning;']
(ROOT / 'architecture_fixed7.mmd').write_text('\n'.join(fixed) + '\n', encoding='utf-8')

scaled = ['%% v0.2 proposal. Requires additional CPU/hosts. Throughput is unmeasured.', 'flowchart TB',
          '    B["Binance WSS — subscriptions partitioned by measured load"]',
          '    CTRL["Housekeeping / StreamSupervisor<br/>control and health only; not every payload"]']
for lane in lanes:
    i = lane['i']
    scaled += [f'    subgraph L{i}["Lane {i} — state owned by symbol"]',
               f'        C{i}["IngressWorker {i}<br/>dedicated RX CPU<br/>old + new on same thread"]',
               f'        P{i}["placex {i}<br/>SPSC BatchRef"]',
               f'        V{i}["ValidatorShard {i}<br/>ADDITIONAL CPU<br/>metadata + {lane["filter"]} state"]',
               f'        S{i}["ArchiveSegmentStore {i}<br/>refs + payload lifetime"]',
               f'        C{i} --> P{i} --> V{i} --> S{i}',
               f'        V{i} -. recycle after completion .-> C{i}', '    end',
               f'    B --> C{i}', f'    CTRL -.-> C{i}', f'    S{i} --> ARCH']
scaled += ['    ARCH["Parallel JSON / ZIP workers<br/>ADDITIONAL CPU or hosts<br/>segment-level dispatch"]',
           '    UP["Parallel B2 upload + bounded retry"]', '    OUT["Committed B2 objects"]',
           '    ARCH --> UP --> OUT',
           '    NOTE["No central per-message bottleneck<br/>100M/s remains an end-to-end benchmark target"]',
           '    ARCH -.-> NOTE', styles,
           '    class ' + ','.join(f'C{x["i"]}' for x in lanes) + ' rx;',
           '    class ' + ','.join(f'P{x["i"]}' for x in lanes) + ' channel;',
           '    class ' + ','.join(f'V{x["i"]}' for x in lanes) + ' state;',
           '    class ' + ','.join(f'S{x["i"]}' for x in lanes) + ',ARCH,UP storage;',
           '    class NOTE warning;']
(ROOT / 'architecture_scaleout.mmd').write_text('\n'.join(scaled) + '\n', encoding='utf-8')

lane_cards = ''.join(f'''<article class="lane {x['style']}">
    <div class="cpu">CPU {x['i']}</div><h3>IngressWorker {x['i']}</h3>
    <div class="market">{x['market']} · {x['kind']}</div>
    <p>Własny TLS / WS<br>Stary + nowy socket<br><strong>Ten sam wątek</strong></p>
    <div class="pool">Prealokowane slaby payloadu</div>
    <div class="down">↓</div><div class="place"><b>placex {x['i']}</b><span>SPSC &lt;BatchRef&gt;</span><small>KANAŁ, NIE ARCHIWUM</small></div>
    <div class="return">↖ recycle po zakończeniu odczytów</div></article>''' for x in lanes)
filters = ''.join(f'<div class="filter {x["style"]}"><b>{x["filter"]} {x["market"]}</b><span>Stan per instrument<br>Generacja + ciągłość</span></div>' for x in lanes)
validators = ''.join(f'<div class="validator"><div class="cpu extra">DODATKOWY CPU</div><b>ValidatorShard {x["i"]}</b><span>Parser metadanych<br>{x["filter"]} per instrument</span><div class="smallstore">SegmentStore {x["i"]}</div></div>' for x in lanes)
page = '''<!doctype html><html lang="pl"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Binance Data Sink · Architektura v0.2</title><style>
:root{--bg:#09111d;--panel:#111e2d;--panel2:#142536;--line:#2b4357;--text:#e9f1f7;--muted:#9eb2c3;--cyan:#7bd9ec;--mint:#83d9b3;--purple:#b9a1f5;--amber:#e9c589;--red:#f1a08a}
*{box-sizing:border-box}body{margin:0;background:var(--bg);color:var(--text);font:15px/1.55 system-ui,-apple-system,Segoe UI,sans-serif}main{max-width:1480px;margin:auto;padding:32px 30px 60px}header{display:flex;gap:28px;align-items:start;justify-content:space-between;margin-bottom:24px}h1{font-size:36px;letter-spacing:-1px;line-height:1.15;margin:9px 0 10px}h2{font-size:22px;line-height:1.3;margin:0 0 10px}h3{font-size:15px;margin:7px 0 3px}.eyebrow{letter-spacing:2px;font-size:11px;text-transform:uppercase;color:var(--purple);font-weight:700}.sub{color:var(--muted);max-width:780px;margin:0}.badge{font-size:11px;border:1px solid #54414a;color:var(--red);background:#2b222b;padding:8px 12px;border-radius:30px;white-space:nowrap;margin-top:8px}.tabs{display:flex;gap:8px;flex-wrap:wrap;border-bottom:1px solid var(--line);padding-bottom:16px;margin-bottom:22px}button{font:inherit;font-size:13px;background:var(--panel);color:var(--muted);border:1px solid var(--line);padding:10px 16px;border-radius:7px;cursor:pointer}button.active{background:#2b2545;color:#efe8ff;border-color:var(--purple)}button:focus-visible{outline:3px solid var(--cyan)}.tab{display:none}.tab.active{display:block}.notice{border-left:3px solid var(--red);background:#251e26;padding:13px 18px;color:#ead0c8;margin:0 0 24px;border-radius:0 6px 6px 0}.notice.good{border-color:var(--mint);background:#142725;color:#c9e7dc}.stage{text-align:center;color:var(--muted);font-size:11px;font-weight:700;letter-spacing:1.6px;text-transform:uppercase;margin:20px 0 12px}.source{background:#24223a;border:1px solid #675083;padding:13px 22px;border-radius:8px;width:max-content;max-width:100%;margin:auto;text-align:center;font-weight:700}.source small{display:block;font-weight:400;color:var(--muted);font-size:11px}.rails{height:23px;margin:0 7.6%;border-left:1px solid var(--line);border-right:1px solid var(--line);border-top:1px solid var(--line);position:relative;margin-top:23px}.rails:before{content:"";height:24px;width:1px;background:var(--line);position:absolute;left:50%;top:-24px}.lanes{display:grid;grid-template-columns:repeat(6,minmax(145px,1fr));gap:12px}.lane{border:1px solid #356358;background:linear-gradient(150deg,#112c2d,#11202d);border-radius:10px;padding:13px 11px;text-align:center}.lane.depth{border-color:#365a75;background:linear-gradient(150deg,#102c3d,#11202d)}.cpu{font-size:10px;letter-spacing:1.3px;font-weight:800;color:var(--mint)}.depth .cpu{color:var(--cyan)}.market{font-size:10px;color:var(--muted)}.lane p{font-size:12px;color:#b9ccd7;line-height:1.65;margin:12px 0}.lane p strong{color:#e5edf1}.pool{font-size:10px;padding:6px 4px;border:1px dashed #466273;border-radius:5px;color:#b4c6d2}.down{text-align:center;color:#789aad;font-size:22px;line-height:1.3;margin:7px 0}.place{background:#162e2f;border:1px solid #497c6b;border-radius:6px;padding:9px 3px}.depth .place{background:#183043;border-color:#426b89}.place b{font-size:15px}.place span{display:block;font-size:11px;font-family:ui-monospace,monospace;margin-top:4px}.place small{display:block;font-size:8px;letter-spacing:.7px;color:var(--muted);margin-top:8px}.return{font-size:8px;color:#9fb8c2;margin-top:10px}.join{height:25px;border-bottom:1px solid var(--line);border-left:1px solid var(--line);border-right:1px solid var(--line);margin:0 7.6%;position:relative}.join:after{content:"";position:absolute;height:21px;width:1px;background:var(--line);left:50%;bottom:-21px}.cpu0{border:1px solid #775049;border-radius:12px;padding:20px;background:#161c29;margin-top:20px}.sectionhead{display:flex;justify-content:space-between;align-items:center;gap:20px;font-size:11px;color:var(--red);letter-spacing:1px;font-weight:700;margin-bottom:15px}.sectionhead span{color:var(--muted);font-size:10px;letter-spacing:0;font-weight:400}.collector{border:1px solid #8065ab;background:#2a2341;border-radius:7px;text-align:center;padding:15px}.collector b{display:block;font-size:20px}.collector span{color:#d0c4e5;font-size:12px}.filters{display:grid;grid-template-columns:repeat(6,minmax(130px,1fr));gap:10px;margin:14px 0}.filter{padding:12px 5px;text-align:center;background:#122b2c;border:1px solid #356357;border-radius:7px;font-size:12px}.filter.depth{background:#142b3f;border-color:#365773}.filter span{display:block;font-size:10px;color:var(--muted);margin-top:6px}.storage{background:#302b20;border:1px solid #786742;border-radius:7px;text-align:center;padding:14px}.storage b{display:block;font-size:17px;color:#f1d59e}.storage span{font-size:12px;color:#cfbf9d}.row{display:grid;grid-template-columns:repeat(3,1fr);gap:12px;margin-top:14px}.box{border:1px solid var(--line);background:var(--panel2);border-radius:7px;padding:15px}.box b{display:block;font-size:14px;margin-bottom:5px}.box span,.box p{font-size:12px;color:var(--muted);margin:0}.box .label{font-size:9px;letter-spacing:1px;color:var(--amber);margin-bottom:6px;font-weight:700}.cloud{border:1px solid #61789b;border-radius:9px;background:#1a2940;text-align:center;max-width:570px;margin:0 auto;padding:14px;font-size:16px;font-weight:700}.cloud small{display:block;font-size:10px;color:var(--muted);font-weight:400}.footnote{font-size:11px;color:var(--muted);margin:19px 0 0}.validators{display:grid;grid-template-columns:repeat(6,minmax(145px,1fr));gap:12px;margin:12px 0 20px}.validator{border:1px solid #756191;background:#251f38;border-radius:8px;padding:14px 8px;text-align:center}.validator b{font-size:13px;display:block;margin:7px 0}.validator span{display:block;font-size:10px;color:#bdb0d0}.extra{color:var(--purple)}.smallstore{border:1px solid #706341;background:#302b20;color:var(--amber);font-size:10px;padding:7px 3px;margin-top:10px;border-radius:4px}.details{display:grid;grid-template-columns:repeat(2,1fr);gap:18px}.detail{padding:24px;border:1px solid var(--line);border-radius:10px;background:var(--panel)}.detail h3{font-size:18px;margin:0 0 12px}.detail p{font-size:14px;color:#c0d0dc;margin:10px 0}code,pre{font-family:ui-monospace,SFMono-Regular,Consolas,monospace}code{font-size:.92em;color:var(--mint)}pre{background:#09131d;border:1px solid #273a4c;border-radius:7px;padding:16px;white-space:pre-wrap;font-size:12px;color:#c5dbe4;line-height:1.8}.fsm{display:grid;grid-template-columns:repeat(5,1fr);gap:10px;margin:20px 0}.fsm div{border:1px solid #715792;background:#28213c;padding:20px 8px;text-align:center;border-radius:8px;font-weight:700;font-size:12px}.fsm small{display:block;color:var(--muted);font-weight:400;font-size:11px;margin-top:8px}.strip{display:flex;gap:24px;flex-wrap:wrap;padding:18px 22px;background:#111f2d;border:1px solid var(--line);border-radius:9px;margin-top:28px}.stat b{display:block;font-size:21px;color:var(--amber)}.stat span{font-size:10px;color:var(--muted)}footer{border-top:1px solid var(--line);margin-top:26px;padding-top:18px;color:var(--muted);font-size:11px}a{color:var(--cyan)}.overflow{overflow-x:auto;padding-bottom:5px}.minwidth{min-width:1000px}.control{color:var(--muted);border:1px dashed #644f82;background:#1c1d30;padding:13px 18px;border-radius:8px;margin-bottom:20px;font-size:12px}.control b{color:#d3c0f3}.key{color:var(--text);font-weight:600}
@media(max-width:700px){main{padding:22px 15px}header{display:block}.badge{display:inline-block;margin-top:16px}h1{font-size:30px}.details{grid-template-columns:1fr}.fsm{grid-template-columns:1fr}.row{grid-template-columns:1fr}.sectionhead{display:block}.sectionhead span{display:block;margin-top:6px}}
@media print{body{background:white;color:black}main{max-width:none}.tabs,.badge{display:none}.tab.active{display:block}.notice,.box,.cpu0,.lane,.place,.filter,.collector,.storage,.cloud,.validator{background:#f5f5f5!important;color:black!important}.sub,.footnote,footer,.box span{color:#333}.overflow{overflow:visible}.minwidth{min-width:0}}
</style></head><body><main><header><div><div class="eyebrow">C++ Data Sink · architektura v0.2 · 25.10.2026</div><h1>Binance Data Sink</h1><p class="sub">Sześć ścieżek odbioru, jawna własność pamięci i rotacja per instrument. Dwa warianty wdrożenia bez ukrywania kosztu downstream.</p></div><div class="badge">PROPOZYCJA · BEZ BENCHMARKU</div></header>
<nav class="tabs" aria-label="Widok architektury"><button class="active" data-tab="fixed" aria-selected="true">01 · Dokładnie CPU 0–6</button><button data-tab="scaled" aria-selected="false">02 · Wariant skalowany</button><button data-tab="ownership" aria-selected="false">03 · Kontrakt placex</button><button data-tab="rotation" aria-selected="false">04 · Rotacja i timestamp</button></nav>
<section id="fixed" class="tab active"><div class="notice"><strong>CPU 0 pozostaje wspólnym wąskim gardłem.</strong> Collector, walidacja, JSON/ZIP, upload i system dzielą ten sam CPU. Ta topologia nie stanowi gwarancji 100 mln wiadomości/s.</div><div class="overflow"><div class="minwidth"><div class="source">BINANCE · WSS<small>Transport TCP → TLS → WebSocket · jawne adaptery feedów</small></div><div class="rails"></div><div class="lanes">LANE_CARDS</div><div class="join"></div><div class="cpu0"><div class="sectionhead">CPU 0 · CAŁY DOWNSTREAM + SYSTEM<span>Komponent logiczny nie oznacza dodatkowego CPU</span></div><div class="collector"><b>DataCollector</b><span>Drain paczek z 6 kanałów · budżet wiadomości i bajtów · parser metadanych</span></div><div class="filters">FILTERS</div><div class="storage"><b>ArchiveSegmentStore</b><span>Magazyn zaakceptowanych danych · odwołania + utrzymanie życia slabów · nie dodatkowe deques stringów</span></div><div class="row"><div class="box"><div class="label">CPU 0 · ARCHIWIZACJA</div><b>JSON → ZIP / ZIP64</b><span>Przetwarzanie na bieżąco. 60 s = logiczne okno, nie jednorazowy gigantyczny join.</span></div><div class="box"><div class="label">CPU 0 · WYJŚCIE</div><b>B2 uploader + retry</b><span>Ograniczony backlog, multipart, jawne potwierdzenie trwałego obiektu.</span></div><div class="box"><div class="label">CPU 0 · STEROWANIE</div><b>StreamSupervisor / Snapshot</b><span>Generacje, ACK rotacji, health i gap recovery. Retry ma jawny limit pamięci i właściciela.</span></div></div></div><div class="down">↓</div><div class="cloud">Backblaze B2<small>Punkt trwałości: potwierdzony, ukończony obiekt — nie samo put do RAM</small></div></div></div><p class="footnote">Przypisanie rynków do CPU 1–6 jest propozycją konfiguracyjną. „trade-feed” wymaga rozróżnienia raw trade i aggTrade; nie zakładamy identycznego schematu na wszystkich rynkach. CPU ID ≠ potwierdzony fizyczny rdzeń.</p></section>
<section id="scaled" class="tab"><div class="notice good"><strong>Ten wariant zmienia ograniczenia sprzętowe.</strong> Walidacja i kompresja otrzymują dodatkowe CPU/hosty. Centralny collector nie dotyka każdego payloadu. Wydajność nadal wymaga pomiaru end-to-end.</div><div class="control"><b>Housekeeping + StreamSupervisor</b> — osobne zasoby na system i sterowanie. Liczba workerów wynika z pomiarów msg/s, B/s oraz rozkładu obciążenia.</div><div class="overflow"><div class="minwidth"><div class="source">BINANCE · PARTYCJONOWANE SUBSKRYPCJE<small>Podział według rzeczywistego obciążenia; stan jednego symbolu ma jednego właściciela</small></div><div class="rails"></div><div class="lanes">LANE_CARDS</div><div class="stage">↓ niezależny konsument każdego kanału ↓</div><div class="validators">VALIDATORS</div><div class="row"><div class="box"><div class="label">DODATKOWE CPU / HOSTY</div><b>Równoległe JSON / ZIP workers</b><span>Przekazanie pracy per segment, nie globalna kolejka każdej wiadomości.</span></div><div class="box"><div class="label">DODATKOWE ZASOBY</div><b>Upload + retry</b><span>Backlog i bufory multipart pod kontrolą. Completion wraca do właściciela pamięci.</span></div><div class="box"><div class="label">CEL, NIE WYNIK</div><b>100 mln wiadomości/s</b><span>Weryfikowane osobno: transport, walidacja, kompresja i trwałe wyjście.</span></div></div><div class="down">↓</div><div class="cloud">Backblaze B2<small>Potwierdzony throughput skompresowanych danych musi pokrywać napływ</small></div></div></div></section>
<section id="ownership" class="tab"><div class="notice good"><strong>placex jest kanałem, nie magazynem na 60 sekund.</strong> SPSC, ring buffer i IPC opisują różne cechy. Bazowo używamy RAM jednego procesu i SPSC per klient.</div><div class="details"><article class="detail"><h3>Hot path klienta</h3><pre>Własny stabilny payload
    ↓
MsgRef { slab, offset, len, ts, generation }
    ↓
lokalna paczka 16 / 32 / 64 rekordów
    ↓ release
SPSC&lt;BatchRef&gt;
    ↓ acquire
Collector / Validator</pre><p><code>put</code> zapisuje metadane, nie cały JSON. Warunek: odbierana pamięć nie może zostać przedwcześnie nadpisana.</p><p>Paczka częściowa musi zostać opublikowana przed oczekiwaniem. Szybki powrót <code>put</code> nie jest tym samym co natychmiastowa widoczność na drugim CPU.</p></article><article class="detail"><h3>Życie pamięci</h3><pre>FREE → RX_WRITING → PUBLISHED
        → VALIDATED / OVERLAP_HELD
        → ARCHIVE_OWNED
        → ENCODED / DOWNSTREAM_DONE
        → RECYCLE → FREE</pre><p>Powrót slotu ringa nie zwalnia automatycznie payloadu. Zwalnianiem zarządza właściciel pamięci po completion downstream.</p><p>Archiwizatory nie zapisują bezpośrednio do jednego wspólnego kanału SPSC recycle. Zwroty agreguje collector / validator.</p></article><article class="detail"><h3>TQ / DDQ nie dublują storage</h3><p>Trzymają <span class="key">stan per instrument</span>, zaakceptowaną generację, watermark, ograniczony bufor overlapu i status luki.</p><p>Zaakceptowane dane trafiają do <span class="key">ArchiveSegmentStore</span>. Slaby mogą pozostać te same — zmienia się własność, nie bajty.</p><p>Wolne archiwum nadal może wyczerpać pool payloadów. Zero-copy nie oznacza nieskończonego RAM.</p></article><article class="detail"><h3>Pełny bufor = jawny stan</h3><p><code>try_put</code> ma ograniczoną pracę i jawnie sygnalizuje brak miejsca. Nie nadpisuje nieskonsumowanych rekordów.</p><p>Nie można jednocześnie zagwarantować: skończonego RAM, dowolnie długiej awarii B2, braku blokowania i braku utraty.</p><p>Polityka: reserve + alarm + określony backpressure / dodatkowy storage / oznaczona luka. Nigdy cichy drop.</p></article></div></section>
<section id="rotation" class="tab"><div class="notice"><strong>Wspólny event jednego instrumentu nie synchronizuje całego rynku.</strong> Przełączenie wymaga stanu per symbol oraz potwierdzeń związanych z generacją połączenia.</div><div class="fsm"><div>ACTIVE(g)<small>Jedno źródło autorytatywne</small></div><div>WARMING(g+1)<small>Nowy socket w tym samym wątku</small></div><div>OVERLAP<small>Ograniczony bufor kandydata</small></div><div>CUTOVER per symbol<small>Dowód ciągłości + barrier</small></div><div>DRAIN OLD<small>ACK, zakończenie starej generacji</small></div></div><div class="details"><article class="detail"><h3>Trade i depth</h3><p>Spot raw trade: symbol + <code>t</code>. aggTrade: odpowiedni adapter <code>a/f/l</code>; to inny rodzaj feedu.</p><p>Spot depth: <code>U/u</code> i pokrycie oczekiwanego update. Futures depth: także reguła <code>pu == previous_u</code>.</p><p>Ciągłość książki nie dowodzi identyczności granic wszystkich archiwizowanych wiadomości. Snapshot nie odtwarza utraconej historii.</p><p>Milczący symbol, zerwany kandydat i zmiana subskrypcji potrzebują timeoutów oraz jawnej polityki, nie ślepego flipu <code>cid</code>.</p></article><article class="detail"><h3>Timestamp ma źródło i zakres</h3><pre>NIC RX       — warunkowo, sprzęt / VM / PHC
KERNEL RX    — recvmsg + ancillary metadata
USER RX      — odbiór chunku w aplikacji
WS COMPLETE  — wiadomość po TLS / WS</pre><p>Pakiet ≠ odczyt TCP ≠ rekord TLS ≠ wiadomość WS. Timestamp chunku nie jest automatycznie dokładnym czasem każdego JSON w nim.</p><p>Epoch w ns + tag źródła/zakresu. Dokładne mapowanie wymaga śledzenia danych przez transport, TLS i WS. Samo włączenie opcji socketu nie wystarczy.</p></article></div></section>
<div class="strip"><div class="stat"><b>100 mln/s</b><span>CEL END-TO-END · NIE ZMIERZONY WYNIK</span></div><div class="stat"><b>30 GB/s</b><span>PRZY ZAŁOŻENIU 300 B / WIADOMOŚĆ</span></div><div class="stat"><b>240 Gb/s</b><span>PAYLOAD · BEZ NARZUTU PROTOKOŁÓW</span></div><div class="stat"><b>1,8 TB / min</b><span>GDY SUROWĄ MINUTĘ TRZYMAMY W RAM</span></div></div>
<footer>Projekt v0.2 · Analiza statyczna 9 plików Python. Szczegółowe decyzje, ograniczenia i źródła: <a href="DECISIONS.md">DECISIONS.md</a>. Model: <a href="architecture_model.json">JSON</a>. Edytowalne grafy: <a href="architecture_fixed7.mmd">FIXED-7</a> / <a href="architecture_scaleout.mmd">SCALE-OUT</a>. Ten plik działa offline, bez CDN i bibliotek zewnętrznych.</footer>
</main><script>document.querySelectorAll('[data-tab]').forEach(button=>{button.addEventListener('click',()=>{document.querySelectorAll('[data-tab]').forEach(b=>{b.classList.toggle('active',b===button);b.setAttribute('aria-selected',b===button?'true':'false')});document.querySelectorAll('.tab').forEach(t=>t.classList.toggle('active',t.id===button.dataset.tab));});});</script></body></html>'''
page = page.replace('LANE_CARDS', lane_cards).replace('FILTERS', filters).replace('VALIDATORS', validators)
(ROOT / 'architecture.html').write_text(page, encoding='utf-8')
print('Generated model, two Mermaid graphs, and offline HTML.')
