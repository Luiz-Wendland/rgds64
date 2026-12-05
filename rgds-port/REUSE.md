# Auditoria de Reutilização P2 (`REUSE.md`)

Auditoria somente leitura sobre os repositórios locais em `/home/luiz/dev/` para orientar a implementação do runtime compartilhado C11 em `rgds-port/runtime/` (P2.2–P2.9), evitando duplicação de esforço e regressões já conhecidas em ARM64 / BananaOS / RG DS Plus.

## Inventário de Repositórios Inspecionados

| Repositório | Branch | Commit | Papel principal |
| --- | --- | --- | --- |
| `/home/luiz/dev/oot-rgds-wt-unified` | `feat/unified-candidate` | `fe66d9a` | Candidato OoT ARM64 unificado (lowmem, VROM, `banana_main`, `frame_clock`, `dobra`, `banana_audio`, `rgds_autosave`, `rgds_settings`) |
| `/home/luiz/dev/oot-rgds-native-consolidation` | `refactor/native-consolidation` | `ab21189` | Consolidação nativa, restauração/selo de overlays (`ad4549e`), launcher/UI BananaOS `bananapanels` |
| `/home/luiz/dev/oot-rgds-overlay-fix` | `fix/oot-overlay-provenance-1179` | `6b95948` | Proveniência e reset de overlays |
| `/home/luiz/dev/oot-rgds-native` | `experimental/bananaos-gles` | `b6eb550` | Timing 20 Hz, fix de pré-buffer de áudio (`START_FRAMES`), base GLES/SDL |
| `/home/luiz/dev/oot-rgds-test` | `main` | `fea0598` | Referência ARM32 (`ovl_reset.c`, `cart_build.c`, `savestate.c`, `rgds/display.c`) |
| `/home/luiz/dev/sm64ex-bananaos-experimental` | `experimental/rgds-rom-later` | `b20e339` | SM64 no RG DS Plus (BananaOS 0.6.0.1 / Panfrost): reservas NOBITS + `mprotect` RO, controles físicos, menu, validação 30/60 Hz |
| `/home/luiz/dev/rgds64` | `dev` | `68eaaee` | Renderer GLES3 single-owner-thread (`rg64_attach_current`, `rg64_present_color`), auditoria ARM64 e benchmark físico |
| `/home/luiz/dev/rgds-dual-screen-ports` | `main` | `1f85f44` | Catálogo/documentação de ports dual-screen (sem runtime C reutilizável) |
| `/home/luiz/dev/mm-3ds-reference` | `main` | `f0b6e1380` | Donor MM (`port/src/`: `arena_shim.c`, `dma_shim.c`, `sched_shim.c`, `ultra_shims.c`, `overlay_statics.c`, `sleep_shim.c`) |
| `/home/luiz/dev/oot-3ds-reference` | `main` | `2e5f58646` | Donor OoT (`port/src/`: mesmos shims base + `syscfb_shim.c`, `runtime_shim.c`, `Locale_Init` em `3ds_main.c`) |

---

## P2.2 — Componentes Críticos (Memória, DMA/VROM/Overlays, Threads/Scheduler, Timers/Eventos, Startup/Cleanup)

### 1. Arenas de Memória ARM64 & Endereçamento Baixo GBI `[0x10000000, 0x80000000)`

- **Componente necessário:** Alocador de arena para o jogo (`PortGame_SystemHeapRegion` / `SystemArena_*`) que garanta todos os ponteiros de runtime (DLs, vértices, texturas geradas, cenas/objetos DMA, buffers de UI) estritamente dentro de `[0x10000000, 0x80000000)`, compatível com `Gfx.words.w1` (32-bit) e livre de colisão com segmentos N64 (`0x00..0x0F`) e KSEG (`>= 0x80000000`).
- **Implementações existentes encontradas:**
  1. Alocador `mmap` de 64 MiB em `[0x40000000, 0x60000000)` com lista duplamente encadeada (`PortRgds_LowInit`, `PortRgds_LowAlloc`, `PortRgds_LowRealloc`, `PortRgds_LowFree`, `PortRgds_LowStats`).
  2. `SystemArena` com tabela hash de ponteiros vivos (`sLive[65536]`) sobre `linearAlloc` (3DS) ou `malloc` (host).
  3. Validação de faixas RW `[0x10000000, 0x80000000)` via `/proc/self/maps` (`PortRgds_AudioRangeOk`).
- **Repositório, branch, commit e caminho de origem:**
  - `oot-rgds-wt-unified` (`feat/unified-candidate` @ `fe66d9a`): `port/native_lowmem.h`, `port/native_lowmem.c` (linhas 1–133) e `port/banana_game_loop.c` (linhas 111–133).
  - `mm-3ds-reference` (`main` @ `f0b6e1380`) / `oot-3ds-reference` (`main` @ `2e5f58646`): `port/src/arena_shim.c` (linhas 1–160).
- **Evidência de funcionamento:** `native_lowmem.c` é usado em `banana_main.c:92` antes de inicializar o jogo; `banana_main.c:89` também valida estaticamente `(uintptr_t)gAudioHeap` dentro de `[0x10000000, 0x80000000)`. `native_lowmem.c` invalida o cache de texturas e proveniência u32/u64 (`retire_texture_memory`) em `LowFree` e encolhimento de `LowRealloc`.
- **Problemas conhecidos:**
  - **Crítico (`arena_shim.c`):** No fallback `#ifndef __3DS__` (`arena_shim.c:34`), `ARENA_ALLOC` chama `malloc()`, que no Linux ARM64 retorna endereços `0x55...` / `0x7f...` (`>= 4 GiB`), truncando ponteiros em `Gfx.words.w1` (`u32`). Além disso, `RegHash` usa `(u32)(uintptr_t)p` e `sLive[65536]` não tem proteção contra saturação da tabela.
  - **Reuso de endereço de textura (`native_lowmem.c:11-19`):** Como a arena tem 64 MiB finitos, um endereço liberado pode ser reutilizado por outra textura gerada sem passar por DMA; omitir a invalidação de cache no `free`/`realloc` causa corrupção visual.
  - **ASLR / colisão de endereço fixo:** `mmap` sem `MAP_FIXED_NOREPLACE` pode retornar outro endereço; `native_lowmem.c:40-47` trata isso checando `p != base` e fazendo `munmap`.
- **Decisão:** **Adaptação** de `oot-rgds-wt-unified/port/native_lowmem.c` (substituindo o `malloc` de `arena_shim.c` para `SystemArena_*` e mantendo o hook de invalidação de cache/textura).
- **Justificativa técnica:** `native_lowmem.c` é pequeno (133 linhas), C11 puro, independe de 3DS, evita colisões de ASLR varrendo `[0x40000000, 0x60000000)` em passos de 64 MiB e resolve na raiz o truncamento de 64-bit em GBI/Acmd.
- **Testes necessários:**
  - Host ASan/UBSan + `qemu-aarch64` (`-no-pie -Wl,-Ttext-segment=0x10000000`): alocação/realocação/coalescência, retorno de todos os ponteiros em `[0x10000000, 0x80000000)`, rejeição/no-op seguro de `free` em ponteiros estrangeiros (como `Overlay_Load`), e disparo do callback de aposentadoria de textura no `free`/`realloc`.

---

### 2. DMA, VROM, Overlays e Gerenciamento de Segmentos

- **Componente necessário:** Transporte DMA VROM->RAM (`PortDma_Init`, `osPiStartDma` / `DmaMgr`), mapa VROM->nativo (`PortRgds_MappedFileBase`, `PortRgds_CopyMappedVrom`) com proveniência u32/u64, e semântica de recarga de `.data`/`.bss` de overlays (`PortOverlayStatics_Init`, `PortOverlayStatics_Reset`, `Overlay_Load`).
- **Implementações existentes encontradas:**
  1. `native_vrom.c`: busca binária $O(\log N)$ em `gRgdsVromRanges` / `gRgdsRetiredVrom` / `gVromMap` (sem scan linear), retornando `1` (cópia mapeada), `0` (ROM crua não reivindicada) ou `-1` (inválido/aposentado/cruzando fronteira), além de rastreamento de intervalos de texturas u32 (`PortRgds_TrackTextureCopy`, `PortRgds_ForgetTextureRange`).
  2. `dma_shim.c`: streaming ou carga em RAM da ROM descomprimida (`baserom-decompressed.z64`) + cache de áudio (`PortDma_CacheAudio`).
  3. `overlay_statics.c` + `loadfragment_shim.c`: snapshot de `.data` em `PortOverlayStatics_Init()` no boot e restauração de `.data` + zero em `.bss` + `Cutscene_ForgetNormalizedRange()` em `PortOverlayStatics_Reset(vromStart)`.
  4. `ovl_reset.c` (`oot-rgds-test`): mecanismo equivalente ARM32 usando `GAME_DATA` e contadores por ator/efeito/kaleido.
  5. `native_overlay_restore.py` / `native_rom_overlay.py` (`oot-rgds-native-consolidation` @ `ad4549e`): restauração e selagem determinística de dados residentes em overlays.
- **Repositório, branch, commit e caminho de origem:**
  - `oot-rgds-wt-unified` (`feat/unified-candidate` @ `fe66d9a`): `port/native_vrom.c` (linhas 1–180).
  - `oot-rgds-native-consolidation` (`refactor/native-consolidation` @ `ab21189`, commit `ad4549e`): `port/native_external_boot.c`, `tools/native_overlay_restore.py`, `tools/native_rom_overlay.py`.
  - `mm-3ds-reference` (`main` @ `f0b6e1380`) / `oot-3ds-reference` (`main` @ `2e5f58646`): `port/src/dma_shim.c`, `port/src/loadfragment_shim.c`, `port/src/overlay_statics.c`.
  - `oot-rgds-test` (`main` @ `fea0598`): `port/ovl_reset.c`.
- **Evidência de funcionamento:** `native_vrom.c` está integrado ao candidato unificado ARM64; `overlay_statics.c` corrige bugs reais de estado persistente em overlays (ex.: `ObjectKankyo` `sIsSpawned` em OoT). `rgds-port/source_vrom.py` já audita a tabela estática ligada.
- **Problemas conhecidos:**
  - **Cópia parcial de faixa alterada (`native_vrom.c:50`):** `if (r->changed && (start != r->start || end != r->end)) return -1;` — leituras parciais de grupos VROM modificados precisam ser rejeitadas para não misturar layout nativo com offsets de ROM N64.
  - **VROM de `overlay_statics.c`:** `OverlayStatics.vromStart` é `uint32_t` (correto para offsets VROM <= 4 GiB), mas `PortOverlayStatics_Reset` depende de seções de linker isoladas por overlay (`ovld_*`/`ovlb_*`) e de `Cutscene_ForgetNormalizedRange` (presente em OoT; verificar existência/equivalente em MM).
  - **Falta de ROM em RAM vs streaming:** Manter a ROM inteira em `malloc()` (`dma_shim.c:98`) consome ~55–64 MiB fora da arena baixa; em dispositivos com pouca RAM, streaming (`fseek`/`fread`) com cache de áudio é preferível, mas exige `PortDma_ReadAudio` em memória para não engasgar.
- **Decisão:** **Reutilização/Adaptação** de `native_vrom.c` (para VROM + proveniência u32) e **Adaptação** de `overlay_statics.c` + `loadfragment_shim.c` (generalizando o hook de pós-reset de cutscenes para ser opcional/por título).
- **Justificativa técnica:** `native_vrom.c` evita o scan linear $O(N)$ por DMA e separa estritamente ranges nativos, aposentados e ROM crua, alinhando-se ao contrato de `source_vrom.py`.
- **Testes necessários:**
  - Busca binária em `PortRgds_CopyMappedVrom` (hit exato, hit parcial em range inalterado, rejeição `-1` em range `changed` parcial ou `retired`, retorno `0` em ROM crua).
  - Teste de `PortOverlayStatics_Init` + `Reset` verificando restauração de `.data` modificado e zeragem de `.bss`.

---

### 3. Threads, Filas de Mensagens, Scheduler Cooperativo/Híbrido e Correções de Deadlock

- **Componente necessário:** Filas `OSMesgQueue` (`osCreateMesgQueue`, `osSendMesg`, `osJamMesg`, `osRecvMesg`), ciclo de vida de threads (`PortRgds_CurrentThread`, `PortRgds_ThreadTransition` para ops 1..6), scheduler tipado (`PortSched_RunTask` -> `PortRgds_RunGraphicsTask` / `PortRgds_RunAudioTask`), e resolução do fluxo cooperativo `Main()` -> `Graph_ThreadEntry(0)` sem matar/travar a thread gráfica.
- **Implementações existentes encontradas:**
  1. `ultra_shims.c`: fila em anel real (`OSMesgQueue`) onde `OS_MESG_BLOCK` em fila vazia/cheia retorna `-1` (não bloqueia em single-thread); `osCreateThread` apenas registra `OSThread*` em `sThreads[32]`; `Port3ds_PumpInput` e `Port3ds_PumpAudio` dirigem cooperativamente `PadMgr_UpdateInputs` e `AudioMgr_HandleRetrace` por frame.
  2. `sched_shim.c`: scheduler síncrono (`Sched_Init`, `Sched_SendNotifyMsg`/`Sched_Notify`) que drena `sc->cmdQueue` imediatamente e dispara `M_GFXTASK` / `M_AUDTASK` + `osViSwapBuffer` + `osSendMesg(task->msgQ, task->msg, OS_MESG_NOBLOCK)`.
  3. `banana_main.c` (`oot-rgds-wt-unified`): sequência explícita no thread principal: `Main(NULL)` -> `Audio_ResetSfx(); Audio_PortInitTables(); Audio_Init(); Audio_InitSound();` -> `Graph_ThreadEntry(NULL);`.
- **Repositório, branch, commit e caminho de origem:**
  - `mm-3ds-reference` (`main` @ `f0b6e1380`): `port/src/ultra_shims.c` (linhas 1–90, 212–270), `port/src/sched_shim.c` (linhas 1–62).
  - `oot-3ds-reference` (`main` @ `2e5f58646`): `port/src/ultra_shims.c`, `port/src/sched_shim.c`, `port/src/3ds_main.c` (linhas 2634–2766).
  - `oot-rgds-wt-unified` (`feat/unified-candidate` @ `fe66d9a`): `port/banana_main.c` (linhas 108–119), `port/banana_game_loop.c` (linhas 101–142).
- **Evidência de funcionamento:** Validado no OoT ARM64 (`banana_main.c` + `banana_game_loop.c`) e no MM/OoT 3DS (`3ds_main.c`).
- **Problemas conhecidos (Pitfalls críticos):**
  - **Deadlock / destruição prematura de `gGraphThread` (`Main()`):** Como `osRecvMesg(&irqMgrMsgQueue, ..., OS_MESG_BLOCK)` retorna `-1` imediatamente no modelo cooperativo, `Main()` sai do seu loop de mensagens e chama `osDestroyThread(&gGraphThread)` (MM) / `osDestroyThread(&sGraphThread)` (OoT) **antes** do runtime chamar `Graph_ThreadEntry(0)`! Se `PortRgds_ThreadTransition` matar ou invalidar a entrada gráfica nesse `DESTROY`, ou se `PortRgds_CurrentThread()` retornar `NULL` depois disso, `PortThread_Get` chama `abort()`.
  - **Cópia opaca de 64 bytes em `OSTask` (`sched_shim.c:42`):** `_Static_assert(sizeof(OSTask) == 64)` falha em LP64 se `OSTask` contiver ponteiros de 64 bits (no `rgds-port` P1.5/P2.1 o dispatch já é tipado via `PortRgds_RunGraphicsTask` / `PortRgds_RunAudioTask`).
  - **Bombardeio de `PadMgr_HandleRetrace`:** Chamar `PadMgr_HandleRetrace` diretamente no pump zera `validCtrlrsMask` via `osContGetQuery` (`ultra_shims.c:216-218`); deve-se chamar `osContGetReadData` + `PadMgr_UpdateInputs` diretamente.
  - **Classificação de threads doadores:** Além de `Graph`, existem threads de `IrqMgr`, `Sched`, `AudioMgr`, `PadMgr`, `SysFlashrom` (MM), `SysSlowly` e `Fault`; todas devem ser aceitas em `CREATE/START/DESTROY` com registro válido em `sPortThreads[32]`, mantendo a thread única proprietária do contexto GL (`rgds64`).
- **Decisão:** **Adaptação** do modelo cooperativo de `ultra_shims.c` + `sched_shim.c` para os hooks `PortRgds_CurrentThread` e `PortRgds_ThreadTransition` em `rgds-port/runtime/`.
- **Justificativa técnica:** `rgds64` exige posse exclusiva de EGL/GLES3 em uma única thread (`rgds64/include/rgds64.h:8`). O modelo cooperativo síncrono evita corridas de GL e deadlocks de `OS_MESG_BLOCK`, desde que `PortRgds_ThreadTransition` trate `Main()`'s `DESTROY` de `gGraphThread` como transição de estado sem invalidar a execução subsequente de `Graph_ThreadEntry(0)`.
- **Testes necessários:**
  - Ciclo completo `Main()` -> `osCreateThread(&gGraphThread)` -> `osStartThread` -> `osRecvMesg` (-1) -> `osDestroyThread(&gGraphThread)` -> `Graph_ThreadEntry(0)` chamando `osGetThreadId(NULL)` / `osSetThreadPri(NULL, ...)`.
  - Controles negativos: fila cheia (`osSendMesg` retorna `-1`), capacidade > 32 threads rejeitada em `CREATE`.

---

### 4. Timers, Relógio Monotônico e Eventos

- **Componente necessário:** Relógio monotônico em domínio de ticks N64 (`OS_CLOCK_RATE` = `46875000` Hz) via `CLOCK_MONOTONIC` (`osGetTime`, `osGetCount`), entrega real de eventos (`osSetEventMesg`, `PortShim_RaiseEvent` para VI/SI/AI/PI), `osSetTimer` / `osStopTimer` com pump explícito (`PortShim_PumpTimers`), e `Sleep_*` sem truncamento (`nanosleep`).
- **Implementações existentes encontradas:**
  1. `ultra_shims.c:123-142`: `TicksNow()` com `clock_gettime(CLOCK_MONOTONIC)` convertendo para `46875000ULL` ticks/s; `osSetEventMesg` + `PortShim_RaiseEvent`; **porém** `osSetTimer` / `osStopTimer` são no-ops silenciosos (`return 0`).
  2. `sleep_shim.c`: `Sleep_*` via `usleep()` (sem `nanosleep`, truncando `u64` para `u32` em `Sleep_Cycles`).
  3. `banana_game_loop.c:91-95, 143-160`: `PortRgds_MonotonicNs()` com `clock_gettime(CLOCK_MONOTONIC)` e loop `wait_until` com disparo periódico de áudio a cada `16666667 ns`.
- **Repositório, branch, commit e caminho de origem:**
  - `mm-3ds-reference` (`main` @ `f0b6e1380`) / `oot-3ds-reference` (`main` @ `2e5f58646`): `port/src/ultra_shims.c` (linhas 93–142), `port/src/sleep_shim.c` (linhas 1–15).
  - `oot-rgds-wt-unified` (`feat/unified-candidate` @ `fe66d9a`): `port/banana_game_loop.c` (linhas 91–95, 143–160).
- **Evidência de funcionamento:** `TicksNow()` e `PortRgds_MonotonicNs()` funcionam em produção nos ports Linux/ARM64.
- **Problemas conhecidos:**
  - **No-op proibido em `osSetTimer` (`ultra_shims.c:138-141`):** O critério P1.5 do `ROADMAP.md` proíbe explicitamente no-op silencioso em timers. É obrigatório implementar fila/lista de `OSTimer*` ativos com rearm/cancelamento, wrap de 64-bit e entrega via `PortShim_PumpTimers(now_ticks)` para `timer->mq`.
  - **Truncamento em `sleep_shim.c:11`:** `usleep((u32)(cycles / 47))` trunca intervalos longos e `usleep` é obsoleto em POSIX.1-2008; usar `nanosleep` com tratamento de `EINTR`.
- **Decisão:** **Adaptação** de `TicksNow()` + `PortShim_RaiseEvent`, e **Substituição** de `osSetTimer`/`osStopTimer`/`Sleep_*` por implementação real baseada em `CLOCK_MONOTONIC` e `nanosleep`.
- **Justificativa técnica:** Garante conformidade com o contrato P1.5 (entrega real de timers, rearm, cancelamento, sem truncamento) e determinismo temporal sem threads extras.
- **Testes necessários:**
  - One-shot e interval timer (rearm), cancelamento antes do vencimento (`osStopTimer`), wrap-around de `OSTime`, e entrega de `PortShim_RaiseEvent(OS_EVENT_VI)` na fila correta.

---

### 5. Startup do Jogo & Cleanup de Recursos

- **Componente necessário:** Sequência de boot entre `rgds_crt.c` (P2.1) e `Main(0)` / `Graph_ThreadEntry(0)`, validação de diretórios isolados e ROM, inicialização de `Locale_Init()` (OoT e lacuna MM), `SysCfb_Init(0)`, e cleanup LIFO determinístico no encerramento.
- **Implementações existentes encontradas:**
  1. `banana_main.c` (`oot-rgds-wt-unified`): valida `--rom` e `--data-dir` isolado (`chdir`), checa header USA 1.0, roda `PortRgds_ExternalBoot()`, valida `gAudioHeap` em `[0x10000000, 0x80000000)`, chama `PortRgds_LowInit()`, `rgds_settings_load`, `rgds_platform_open`, `gfx_init`, `Port3ds_AudioInit`, `PortOverlayStatics_Init`, `PortDma_Init`, `Locale_Init()`, `gViConfigModeType = 0`, `Main(NULL)`, `Audio_*Init*`, `Graph_ThreadEntry(NULL)`, e no shutdown faz `PortSram_FlushNow()`, `rgds_platform_close()`, `PortRgds_LowShutdown()`.
  2. `oot-3ds-reference/port/src/3ds_main.c:2634-2766` vs `mm-3ds-reference/port/src/3ds_main.c`: OoT chama `Locale_Init()` e `Audio_*` antes de `Graph_ThreadEntry(0)`; MM tem `gPortMmAudio` condicional.
  3. `rgds-port/runtime/src/rgds_runtime.c` (P2.1): já fornece DAG de inicialização com rollback e limpeza LIFO.
- **Repositório, branch, commit e caminho de origem:**
  - `oot-rgds-wt-unified` (`feat/unified-candidate` @ `fe66d9a`): `port/banana_main.c` (linhas 46–120).
  - `oot-3ds-reference` (`main` @ `2e5f58646`): `port/src/3ds_main.c` (linhas 2634–2766), `port/src/syscfb_shim.c`, `port/src/runtime_shim.c`.
- **Evidência de funcionamento:** Fluxo de startup/shutdown de `banana_main.c` validado no boot nativo ARM64 do OoT.
- **Problemas conhecidos:**
  - `banana_main.c:79` hardcoda o nome do diretório de dados (`"oot-rgds-native"`) e checa header específico de OoT USA 1.0 (`\x80\x37\x12\x40`, `'E'`, `0`). No runtime compartilhado P2, isso deve ser parametrizado pelo descritor do título.
  - Em caso de falha parcial durante o boot (ex.: falha após `PortRgds_LowInit()` e `rgds_platform_open()`), `banana_main.c` tem retornos antecipados que pulam `PortRgds_LowShutdown()`. O DAG + LIFO de `rgds_runtime.c` (P2.1) já resolve esse problema se todos os subsistemas forem registrados nele.
- **Decisão:** **Adaptação** da ordem de inicialização de `banana_main.c` para nós do DAG de `rgds-port/runtime/src/rgds_runtime.c`.
- **Justificativa técnica:** Preserva exatamente as pré-condições exigidas por `Main(0)` (arena baixa, overlays, DMA, locale, VI=0, thread atual registrada) enquanto elimina vazamentos em falhas parciais via rollback LIFO.
- **Testes necessários:**
  - Simulação de falha em cada estágio do DAG (arena, DMA, áudio, plataforma) garantindo rollback LIFO completo sem leaks no ASan.

---

## P2.3 – P2.9 — Inventário de Candidatos para Próximas Fases

### P2.3 — Reconstrução de Assets no Primeiro Boot (Auditoria Profunda)

#### 2.3.1 Boot Externo Autenticado, Tabela de Overlays & Payload `RGDSXP1`

- **Componente necessário:** Loader de primeiro boot (`PortRgds_ExternalBoot`, `PortRgds_ExternalRestore`) que valide o registro de confiança selado (`.rgds_boot_trust`), autentique `external-data.bin` via SHA-256 **antes** da primeira escrita em memória, e restaure reservas de dados residentes e spans de overlays (`.rgds_overlay_restore`).
- **Implementações existentes encontradas:**
  1. `native_external_load.h` / `native_external_load.c` + `native_external_boot.c` (`oot-rgds-wt-unified`): formato `RGDSXP1\0` (header 48B little-endian: magic 8B + `page_size` u32 + `count` u32 + `runtime_id` 32B; entradas 48B com `dest` u64 + `size` u64), janela estrita `[0x20000000, 0x40000000)`, checagem de sobreposição com `data` e `ranges`, SHA-256 próprio antes de `memcpy`.
  2. `native_external_boot.c` (`oot-rgds-native-consolidation`) + `tools/native_overlay_restore.py` + `tools/native_rom_overlay.py`: estende o boot com `.rgds_overlay_restore` (256 spans max, `ovld_ovl_*` RW não-executável, fora de `PT_GNU_RELRO`), e deriva spans in-place para `ovl_En_Sth`, `ovl_Magic_Wind`, `ovl_Boss_Ganon` a partir da ROM.
- **Repositório, branch, commit e caminho de origem:**
  - `oot-rgds-wt-unified` (`feat/unified-candidate` @ `fe66d9af3e4f070498f7d1a5d2d1466438f56088`): `port/native_external_load.h` (linhas 1–45), `port/native_external_load.c` (linhas 1–66), `port/native_external_boot.c` (linhas 1–206).
  - `oot-rgds-native-consolidation` (`refactor/native-consolidation` @ `ab2118931891a3a7edb86abe2932c9864ffe42bc`): `port/native_external_boot.c` (linhas 1–204), `tools/native_overlay_restore.py` (linhas 1–67), `tools/native_rom_overlay.py` (linhas 1–220).
- **Evidência de funcionamento:** Integrado ao boot de `oot-rgds-wt-unified` (`banana_main.c`) e auditado por `native_overlay_restore.py` / `native_rom_overlay.py` em builds ARM64 USA 1.0.
- **Problemas conhecidos:**
  - `oot-rgds-wt-unified/port/native_external_boot.c:135-137` abre `"cache/external-data.bin"` e faz fallback para `"external-data.bin"`, enquanto `oot-rgds-native-consolidation/port/native_external_boot.c:135` abre apenas `"external-data.bin"`; ambos usam `O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK` + `fstat` (`S_ISREG`).
  - `native_external_load.c` não chama `mprotect(..., PROT_READ)` após restaurar porque as seções `.rgds_resident_*` são `SHF_WRITE`; proteção RO pós-carga precisa de isolamento por página (como no padrão SM64 abaixo).
  - `native_rom_overlay.py` contém regras específicas de OoT (`ovl_Magic_Wind`, `ovl_Boss_Ganon`, `ovl_En_Sth`) e depende de `PIN` do donor OoT; não pode ir para o core compartilhado sem parametrização por família.
- **Decisão:** **Adaptação** do protocolo `PortRgds_ExternalRestore` + `.rgds_boot_trust` + `.rgds_overlay_restore` para o núcleo compartilhado `firstboot` em `rgds-port/runtime/`, combinando a autenticação pré-escrita com o isolamento `NOBITS` + `mprotect(PROT_READ)` abaixo.
- **Justificativa técnica:** Garante fail-closed antes de qualquer escrita em memória (rejeitando `runtime_id`, `page_size` `{4096, 16384, 65536}`, tamanho ou SHA-256 inválidos) e suporta restauração in-place de `.data` de overlays antes de `rgds_overlay_statics_register`.
- **Testes necessários:**
  - Rejeição pré-escrita de magic/runtime_id/page_size/tamanho/SHA-256 inválido ou sobreposição de destino; validação de `gRgdsExternalBootTrust` não selado (`zero_digest`).

#### 2.3.2 Reservas `NOBITS`, `mprotect(PROT_READ)` & Auditoria de ELF

- **Componente necessário:** Isolamento de seções de dados reconstruídos em `NOBITS` page-aligned no ELF distribuível (0 bytes proprietários no binário), verificação estrutural do ELF (`PT_LOAD` RW NX, sem sobreposição com `PT_GNU_RELRO`), e transição para `PROT_READ` após reconstrução.
- **Implementações existentes encontradas:**
  1. `collision.ld` + `link_collision.py` + `banana_rom_tables.c` (`sm64ex-bananaos-experimental`): move 47 tabelas de colisão via `objcopy --rename-section=.rodata.<sym>=.banana_collision.<sym>,alloc,data` para `.banana_collision (NOLOAD) : ALIGN(CONSTANT(MAXPAGESIZE))` inserida `AFTER .bss`. No boot, `banana_rom_collision_init()` lê `collision.arm64` (`SM64COL1`), valida CRC32 por span e chama `mprotect(__banana_collision_start, length, PROT_READ)`.
  2. `prepare_rom.py` + `audit_elf.py` (`sm64ex-bananaos-experimental`): decompressor `MIO0`, conversão de sprites (`rgba16`/`red_ia16` -> `BMMP`), animações/demos DMA ARM64 (`<I4xQ` + `<6h4xQQI4x`, byte-swap s16), escrita atômica (`NamedTemporaryFile` + `fsync` + `os.replace`) e scanner negativo `audit_elf.py` (que ainda detectou 384B de vértices nativos no ELF convencional).
  3. `source_static.py` + `source_vrom.py` (`rgds-port`): lowering de `Gfx.words.w1` (`.rgds_addr_fixups`) e auditoria fail-closed de `.rgds.asset.<segment>` (`gVromMap` / `gVromMapCount`, `base_subtract`, sem relocações dinâmicas/RELR sobrepondo fixups ou mapa VROM).
  4. `rgds_dma_vrom.h` / `rgds_dma_vrom.c` (`rgds-port/runtime/`): `rgds_vrom_bind_reconstructor(ctx, fn, user_ctx)` e `rgds_vrom_read` / `rgds_vrom_resolve` (que exigem `reconstructed == true` e `provenance_size > 0 && provenance_digest != 0`, invocando `g_dma.reconstructor` quando `!reconstructed` em `rgds_vrom_read`).
- **Repositório, branch, commit e caminho de origem:**
  - `sm64ex-bananaos-experimental` (`experimental/rgds-rom-later` @ `b20e339f593947eafa13f3797d2109cd84f5d335`): `tools/collision.ld` (linhas 1–12), `tools/link_collision.py` (linhas 1–93), `tools/prepare_rom.py` (linhas 1–153), `tools/audit_elf.py` (linhas 1–75), `src/banana_rom_tables.c` (linhas 1–109).
  - `rgds-port-workspace/rgds-port` (`feat/rgds-port-convert` @ `4c502433039bb60891347cc9c77c5333fdf3b214`): `source_static.py` (linhas 1–286), `source_vrom.py` (linhas 1–148), `runtime/include/rgds_dma_vrom.h` (linhas 1–112), `runtime/src/rgds_dma_vrom.c` (linhas 165–260).
- **Evidência de funcionamento:** `.banana_collision` + `mprotect(PROT_READ)` validados em QEMU AArch64 e hardware RG DS Plus (`b20e339`). `source_static.py`, `source_vrom.py` e `rgds_dma_vrom.c` passam em todos os testes P1/P2.2 host e ARM64.
- **Problemas conhecidos:**
  - `source_vrom.py:49` atualmente exige `typ == 1` (`SHT_PROGBITS`) para `.rgds.asset.<segment>`. Para reservas `NOBITS` (`SHT_NOBITS`, `typ == 8`) reconstruídas no primeiro boot, o auditor e o linker script precisam aceitar `NOBITS` page-aligned (`ALIGN(CONSTANT(MAXPAGESIZE))` pós-`.bss`, fora de `PT_GNU_RELRO`).
  - `audit_elf.py` (SM64) usa `crc32` por span de colisão; para `rgds-port` manter SHA-256 (consistente com `source_assets.py` e `native_external_boot.c`).
- **Decisão:** **Reutilização/Adaptação** do padrão `collision.ld` (`NOLOAD` / `ALIGN(CONSTANT(MAXPAGESIZE))` `AFTER .bss`) + `link_collision.py` (verificação ELF64 AArch64 sem overlap com `PT_GNU_RELRO` ou file-backed) + `mprotect(PROT_READ)` para `.rgds.asset.*`, integrando ao `rgds_vrom_bind_reconstructor` existente.
- **Justificativa técnica:** Elimina qualquer byte proprietário do ELF distribuível, impede escrita acidental após o boot via MMU (`PROT_READ`), e mantém o contrato já auditado por `source_vrom.py` e `rgds_dma_vrom.c`.
- **Testes necessários:**
  - Fixture AArch64 em QEMU validando seção `NOBITS` page-aligned pós-`.bss`, ausência de overlap com `PT_GNU_RELRO`, restauração via `rgds_vrom_bind_reconstructor`, `mprotect(PROT_READ)` e falha controlada (`SIGSEGV` ou rejeição) em escrita pós-selo.

#### 2.3.3 Pipeline de Assets P1.7.3 & Extratores Doadores (OoT vs MM)

- **Componente necessário:** Separação entre motor compartilhado de conversão/layout (`source_assets.py`) e regras específicas por título (OoT vs MM): identificação de ROM, descompressão Yaz0/zlib/`.yar`, XMLs/ZAPD vs `extase_oot64`, texto e áudio.
- **Implementações existentes encontradas:**
  1. `source_assets.py`, `source_asset_headers.py`, `source_geometry_headers.py` (`rgds-port`): contratos explícitos N64 (32-bit BE) -> ARM64 (LP64 LE) para 10 categorias (`texture_tlut`, `vertex`, `display_list`, `matrix`, `collision`, `skeleton_limb`, `animation`, `scene_room`, `message`, `audio`) e `FirstBootReconstructor` determinístico.
  2. `oot-3ds-reference`: `Makefile.3ds` (`VERSION=ntsc-1.0`, `OOT_VERSION=NTSC_1_0`), `baseroms/*/checksum*.md5` + `config.yml`, `tools/decompress_baserom.py` (`crunch64.yaz0` / `zlib` para iQue, CRC `CIC_X105`/`CIC_6102_7101`, swap `.v64` `0x37` / `.n64` `0x40` -> `.z64` `0x80`), `tools/assets/extract/extract_xml_z64.py` (`extase_oot64`, sem `ZAPD`), `tools/extract_text.py` (mensagens OoT terminadas em `0x02`), `tools/extract_audio.py` + `tools/audio/extraction/audio_extract.py`.
  3. `mm-3ds-reference`: `Makefile.3ds` (`VERSION=n64-us`, `MM_VERSION=N64_US`), `baseroms/n64-us` & `n64-jp-1.1` (`checksum*.md5` + `config.yml`), `tools/decompress_baserom.py` (mesmo padrão Yaz0/`CIC_X105` + `pad_rom` `0xFF`), `tools/extract_assets.py` (usa `tools/ZAPD/ZAPD.out` + `tools/ZAPDConfigs/MM/Config.xml` `--cs-float both`), `tools/extract_yars.py` (exclusivo MM: arquivos `.yar` em `archives:` com tabela BE de offsets + blocos Yaz0 concatenados), `tools/extract_text.py` + `tools/text/msgdis.py` (itens/opcodes MM), `tools/extract_audio.py` + `tools/audio/extraction/audio_extract.py` (idêntico ao OoT!).
- **Repositório, branch, commit e caminho de origem:**
  - `rgds-port-workspace/rgds-port` (`feat/rgds-port-convert` @ `4c502433039bb60891347cc9c77c5333fdf3b214`): `source_assets.py` (linhas 1–1140), `source_asset_headers.py` (linhas 1–135), `source_geometry_headers.py` (linhas 1–117).
  - `oot-3ds-reference` (`main` @ `2e5f586466b95fd64eb82914a1fc5e83e3de3f94`): `Makefile.3ds`, `port/asset_srcs.mk`, `baseroms/*/checksum*.md5`, `baseroms/ntsc-1.0/config.yml`, `tools/decompress_baserom.py`, `tools/extract_assets.sh`, `tools/assets/extract/extract_xml_z64.py`, `tools/extract_text.py`, `tools/extract_audio.py`, `tools/audio/extraction/audio_extract.py`.
  - `mm-3ds-reference` (`main` @ `f0b6e1380337f01a6a3800872f70ccf4a5b6c4e8`): `Makefile.3ds`, `port/asset_srcs.mk`, `baseroms/*/checksum*.md5`, `baseroms/n64-us/config.yml`, `tools/decompress_baserom.py`, `tools/extract_assets.py`, `tools/extract_yars.py`, `tools/extract_text.py`, `tools/text/msgdis.py`, `tools/extract_audio.py`, `tools/audio/extraction/audio_extract.py`.
- **Evidência de funcionamento:** `source_assets.py`, `source_asset_headers.py`, `source_geometry_headers.py` e `conversion.py` passam na suíte P1 com `--mm /home/luiz/dev/mm-3ds-reference --oot /home/luiz/dev/oot-3ds-reference`. `audio/extraction/audio_extract.py` é byte-a-byte idêntico entre OoT e MM (`diff -q` sem diferenças).
- **Problemas conhecidos:**
  - **Extrator diferente por família:** OoT usa Python puro (`extase_oot64`), enquanto MM ainda invoca `ZAPD.out` + `extract_yars.py` (`.yar`). Em runtime C no dispositivo alvo, não se pode depender de `ZAPD.out`; `FirstBootReconstructor` precisa ler diretamente os segmentos/`.yar` descomprimidos usando os contratos de `source_assets.py`.
  - **ROMs de entrada:** `decompress_baserom.py` aceita `.z64` (`0x80`), `.n64` (`0x40`, word-swap 32-bit), `.v64` (`0x37`, byte-swap 16-bit) e valida MD5 antes/depois da descompressão Yaz0 (`dmadata_start`: `0x7430` OoT NTSC 1.0, `0x1A500` MM n64-us).
  - **Diferenças de texto e áudio:** `MessagePayload` tem tabelas de itens/comandos distintas entre OoT e MM; em áudio, `Sequence` / `AudioTable` / `SampleBank` / `SoundFont` compartilham o mesmo motor (`audio_extract.py`), mudando apenas os endereços VRAM de `gSoundFontTable`, `gSequenceFontTable`, `gSequenceTable`, `gSampleBankTable` no `config.yml` de cada título.
- **Decisão:** **Reutilização** do núcleo de `source_assets.py` + `audio_extract.py` como motor compartilhado (`shared core`), com tabelas de versão/ROM, descompressor `.yar` (MM) e decodificadores de mensagem isolados em perfis por família (`oot` vs `mm`).
- **Justificativa técnica:** Separa 100% as regras invariantes N64->LP64 (GBI, Vtx, Mtx, CollisionHeader, Skeleton, Animation, Scene/Room, AudioTable/SoundFont) das especificidades de cada ROM (`dmadata_start`, checksums, `.yar` no MM, tabelas de mensagem).
- **Testes necessários:**
  - Testes de regressão de `FirstBootReconstructor` cobrindo as 10 categorias em buffers sintéticos BE -> LE/LP64, normalização `.z64`/`.n64`/`.v64`, descompressão Yaz0 + `.yar` (MM), e rejeição de ROMs com checksum inválido ou `DList`/`Scene`/`Message` sem terminador.

---

### P2.4 — Integração RGDS64 / GLES3 / Panfrost

- **Implementações existentes:**
  - `rgds64` (`dev` @ `68eaaee`): `include/rgds64.h`, `renderer/gles.c`, `adapters/oot/oot_gpu.c`, `docs/NATIVE-RUNTIME.md`. Expõe `rg64_attach_current` (contexto EGL/GLES3 pertencente ao caller, sem `GLX`) e `rg64_present_color` (ou passe de textura dedicado `--present texture` para contornar quirks de blit).
  - `oot-rgds-native-consolidation` (`ab21189`): `port/banana_platform.c`, `port/gfx_rgds_gles.c`. Usa `SDL_VIDEODRIVER=offscreen` + `SDL_BANANA_PANELS=stack` (`bananapanels` GLES3) no BananaOS.
- **Decisão:** **Reutilização** direta de `rgds64` (`rg64_attach_current`) na thread única proprietária, sem alterar o renderer `rgds64`.
- **Problemas conhecidos:** `rgds64` é estritamente single-thread (`rgds64.h:8`); nunca chamar de threads de áudio/input nem intercalar chamadas GL externas. No BananaOS, `SDL_BANANA_PANELS` pode fazer fallback para readback no GBM; verificar `SDL_BANANA_TRACE=1`.
- **Testes necessários:** Smoke surfaceless/pbuffer + validação de `PortRgds_RunGraphicsTask` retornando `0` antes de `osViSwapBuffer`.

### P2.5 — Áudio e Sincronização

- **Implementações existentes:**
  - `oot-rgds-wt-unified/port/banana_audio.c` (e fix `b6eb550` em `oot-rgds-native`): fila SDL2 PCM16 estéreo 32 kHz, controle de pré-buffer (`START_FRAMES = 1024`) antes de despausar `SDL_PauseAudioDevice(dev, 0)`, detecção de underrun (`queued == 0`), `Port3ds_AudioQueuedFrames()` descontando `gPortAudioMargin = 256`, e `MAX_QUEUED_FRAMES = 6400`.
  - `mm-3ds-reference/port/src/audio_3ds.c` & `audio_microcode.c`: reimplementação C da microcode Acmd (`aspMain`).
- **Decisão:** **Reutilização/Adaptação** de `banana_audio.c` para os hooks `PortRgds_AudioSetRate`, `PortRgds_AudioQueuedFrames`, `PortRgds_AudioSubmit`, combinada com `audio_microcode.c` para `PortRgds_RunAudioTask`.
- **Problemas conhecidos:** Iniciar o playback SDL antes de atingir `START_FRAMES` causa xruns/engasgos iniciais (corrigido em `b6eb550`). Em MM, `gPortMmAudio` (`ultra_shims.c:240`) ainda precisa de habilitação/validação completa.
- **Testes necessários:** Contagem de frames enfileirados `<= UINT32_MAX/4u`, alinhamento 8 bytes e tamanho `<= 0x40000` em `PortRgds_AudioSubmit`, e ausência de xruns em janela de 60s.

### P2.6 — Controles, Duas Telas ("Dobra") e Touchscreen

- **Implementações existentes:**
  - `oot-rgds-wt-unified/port/dobra.h` & `dobra_frame.c`: compositor dual-screen `dobra_present` agnóstico ao backend (`DobraBackend` com `draw` e `swap`), travando em `swap_failed` até recuperação segura.
  - `oot-rgds-wt-unified/port/banana_physical_input.h`, `banana_hotkeys.h`, `banana_input_remap.h`, `rgds_panel.c`.
  - `sm64ex-bananaos-experimental` (`b20e339`): `src/banana_bottom.c`, `src/banana_ui.c`, `alo-hook.patch` — mapeamento físico validado no RG DS Plus (`BTN_Z` 309 no F2, `BTN_START` 315, A 305, etc.).
- **Decisão:** **Reutilização** de `dobra.h`/`dobra_frame.c` para layout dual-screen e **Adaptação** do mapeamento de `banana_physical_input.h`.
- **Problemas conhecidos:** Não abrir um segundo DRM master enquanto o menu/SDL detiver o display (`ARM64-RUNTIME-AUDIT.md:14`).
- **Testes necessários:** `dobra_present` com dimensões válidas/inválidas e latching de `swap_failed`; leitura de botões físicos e toque mapeado para `320x240` inferior.

### P2.7 — Saves, Persistência e Suspensão

- **Implementações existentes:**
  - `oot-rgds-wt-unified/port/rgds_autosave.h` & `rgds_autosave.c` (commits `1f75632`, `6fca3f7`, `12ac7c7`): separação entre serializador e flush em disco, escrita atômica (`temp` + `fsync` + `rename` + `fsync` de diretório) com injeção de falhas (`RGDS_AUTOSAVE_TESTING`), e portões de segurança (`RgdsAutosaveGate`).
  - `mm-3ds-reference/port/src/dma_shim.c:254-335`: buffer SRAM 32 KiB com debounce (`PortSram_Tick` a cada ~0.5s e `PortSram_FlushNow` no exit).
  - `mm-3ds-reference/src/code/sys_flashrom.c`: contrato para os 4 hooks `PortRgds_Flash*` (MM-only).
- **Decisão:** **Reutilização** do padrão de escrita atômica de `rgds_autosave.c` para implementar `PortRgds_SramTransfer` e os 4 hooks `PortRgds_Flash*` (MM).
- **Problemas conhecidos:** `oot-rgds-test/port/savestate.c` copia `.data`/`.bss` brutos e é incompatível entre ARM32 e ARM64 (`ARM64-RUNTIME-AUDIT.md:12`); não migrar savestates ARM32. Em `PortRgds_FlashRead`, falha deve deixar `dst` intacto.
- **Testes necessários:** Testes de injeção de falha em cada etapa (`create`, `partial write`, `fsync`, `rename`, `dir sync`) garantindo que o save anterior permaneça íntegro.

### P2.8 — Menu, Configurações e Overlay

- **Implementações existentes:**
  - `oot-rgds-wt-unified/port/rgds_settings.h`, `rgds_settings.c`, `rgds_settings_panel.c`, `perf_overlay.c`.
  - `sm64ex-bananaos-experimental/src/banana_menu.c` & `banana_menu.h`: menu no painel inferior com pausa do dispositivo de áudio SDL durante a suspensão do loop.
- **Decisão:** **Adaptação** de `rgds_settings.c` + `rgds_settings_panel.c` (arquitetura orientada a capacidades `RGDS_CAP(...)` e validação antes de persistir).
- **Problemas conhecidos:** `rgds_settings.h` lista opções específicas de OoT (`RGDS_FAST_KING_ZORA`, etc.); no runtime compartilhado P2, o registro deve aceitar descritores por jogo.
- **Testes necessários:** Persistência e recarga de configurações em diretório privado, rejeição de candidato inválido sem alterar arquivo salvo.

### P2.9 — Performance e Frame Pacing (320×240 @ 60 FPS)

- **Implementações existentes:**
  - `oot-rgds-wt-unified/port/frame_clock.h` & `frame_clock.c` (commit `29b2ee4` em `oot-rgds-native`): separa cadência lógica fixa (`50 ms` = 20 Hz em OoT/MM; configurável para 30 Hz em SM64) de apresentação a 20/30/60 Hz, com `swap_lead_ns` adaptativo (teto `4 ms`), descarte gracioso de poses intermediárias sob atraso sem acelerar a lógica seguinte, e métricas p95/p99.
- **Decisão:** **Reutilização** direta de `frame_clock.c` (parametrizando `UPDATE_NS` pelo título: 50 ms para Zelda, 33.33 ms para SM64).
- **Problemas conhecidos:** Em `rgds64/docs/NATIVE-RUNTIME.md`, o replay misto em hardware atingiu ~26.04 ms/frame com perfil normal de CPU/GPU vs 33.98 ms sob menu/SSH; a medição real de gameplay 60 FPS depende de P2.4 + P2.5 integrados.
- **Testes necessários:** Simulação determinística com clock mockado verificando invariância da cadência lógica após overruns e cálculo de percentis p95/p99.


### P2.3 corrective audit (pre-P2.10)

Corrected MM YAR framing against the pinned donor's `tools/extract_yars.py`: first word is header length, following words are relative block end offsets, not absolute starts. Bounded Yaz0 output; reject overrun rather than clipping backreferences. DMA now requires a complete terminator and valid physical extents; SYMS entries are not readable ROM payloads. ROM byte swapping avoids boxing millions of Python integers. Corrected donor JP metadata (MM DMA 0x1C050 and the pinned decompressed checksum for each JP profile); USA builds remain the target, JP runtime support is not certified. `tests/rom-formats.py` passed locally with the exact new decoder blob and synthetic donor-format controls. The older P2.3 Python test fixture is corrected; complete suite and real title reconstruction still pending. P2.10 remains not started as a cumulative acceptance gate; finish the individual subsystem corrections first.


### P2.2 corrective audit (pre-P2.10)

The MM donor n64-us `tools/filelists/n64-us/all.csv` (blob `568749e0`) lists 1552 rows; actor/effect tables contain 574 `DEFINE_ACTOR` and 32 `DEFINE_EFFECT_SS` declarations (OoT 426 and 36 respectively, source census, not a runtime count). Previous 256 VROM / 128 overlay caps could not represent title-scale tables. Bounded caps now 4096 / 1024. VROM and overlay table registration roll back a rejected batch; conflicting duplicate overlay keys are rejected, identical registration preserves the original snapshot. Reconstructed VROM requires nonzero caller provenance marker and checked span (not cryptographic content verification). Exact patched module/header and `test_vrom_atomic.c` ran on host GCC `-Wall -Wextra -Werror -fsanitize=address,undefined -no-pie`, with 1552 VROM and 606 overlay synthetic rows, rollback, missing provenance and reset controls: PASS. Full SDK and real donor runtime remain pending.


### P2.3 native ROM container decoding (corrective review)

Added `rgds_rom_wire.h/.c`: native bounded Yaz0, DMA table and segment extraction, MM relative YAR archive unpacking. Reuses the P1 `wire.yaz0-bounded@1` two-pass algorithm; avoids duplicate donor symbol. Caller-owned buffers, measurement mode, no malloc, no partial output on malformed immutable input, explicit SYMS rejection and size/capacity checks. Host GCC `-std=c11 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer -no-pie` with exact `test_rom_wire.c`: PASS (compressed backrefs, malformed/truncated data, output bounds/overlap, YAR relative framing and corrupt later block, DMA sentinels and extent mismatch). Integrated source inventory and host/ARM64 test commands; SDK run pending. Raw extraction is not LP64 reconstruction or actual title provider integration. No ROM, assets, private build or CI marker. P2.10 not started.


### P2.3/P2.4 texture storage parity (corrective review)

The existing OoT native adapter patch `0027-donor-native-texture-byte-order.patch` at `b5258455` (blob `3e1951ef`) explicitly reads compiled u64/u32 texture arrays via address ^7/^3. Previous P2.3 per-texel endian conversion (or raw CI/I/IA copy) was incompatible. C reconstruction now reverses each declared storage word for all nine formats; Python asset reconstruction uses the matching public metadata alignment. Updated original synthetic expectations, added compiler-array parity test and host/ARM64 suite commands. Exact changed C texture fragment, original header and `test_texture_storage.c` passed host GCC ASan/UBSan; Python helper passed u32/u64 parity and invalid span tests. Full reconstruction suite and actual donor image parity are still pending. Provider manifests must change their reconstruction version/rules digest before accepting caches built with the obsolete transform. No change to renderer fidelity policy or P2.10 status.


### P2.4/P2.5 shared OSTask ABI (corrective review)

Both pinned donors declare an OSTask union; the former independent video/audio runtime mirrors were structs with different guards and incompatible combined includes. Shared `rgds_ostask.h` now supplies a single union and checks LP64 size 120, alignment 8, field offsets and union overlap. `rgds_port_hooks.h` uses the matching union forward declaration. Host GCC `-std=c11 -Wall -Wextra -Werror`: exact new full video/audio headers compiled and `test_task_abi.c` ran in both inclusion orders. Also passed both orders with each pinned donor sptask.h included first, after applying the existing `abi.n64-scalars@1` LP64 transformations to the exact pinned ultratypes.h files. Six runs PASS. Reproduce the standalone fixture with `cc -std=c11 -Wall -Wextra -Werror -Irgds-port/runtime/include rgds-port/runtime/tests/test_task_abi.c -o /tmp/rgds-task-abi && /tmp/rgds-task-abi`, and repeat with `-DRGDS_AUDIO_FIRST`. For donor tests use the converted include directory and `-D_LANGUAGE_C -include PR/sptask.h` (MM) or `-include ultra64/sptask.h` (OoT). This closes the header/ABI collision only; real RGDS64 rendering and audio backends, full ARM64 runtime build and hardware acceptance remain pending. No CI build was launched. P2.10 not started.


### P2.3 first-boot cache v2 (corrective review)

Separated actual cache read/write from firstboot flow and moved the original SHA-256 implementation unchanged. Format v2 intentionally invalidates v1 after the texture-order correction. Validate header, identity, version, extent and rules before allocating the payload; one exact-sized allocation, no full-file copy. Require a pinned ROM digest for cache-only startup; ENOENT at the configured ROM path may fall back to that verified cache, not malformed ROM, permissions or other I/O errors. Bound provider output before hashing; don't retry OOM or I/O as cache invalidation. Unique same-directory temporary file, fsync then atomic rename, directory fsync; post-rename directory-fsync failure is an uncertain durability outcome, not guaranteed rollback. Reject special/symlink cache files and avoid blocking on FIFO. SHA-256 is integrity/identity checking, not cryptographic authentication of an attacker-rewritten cache; real title providers must validate the actual reconstructed layout/content before publishing/consuming it.

Verified exact new cache and SHA modules with GCC ASan/UBSan and Clang (-Wall -Wextra -Werror), malloc-wrap assertion of one payload allocation, six fault-injection paths, stale version, wrong identity, corrupt/oversize/FIFO/symlink controls. Exact C/Python cache bytes identical, bidirectional cross-read and negative controls PASS. Full patched firstboot.c compiled and actual firstboot flow linked with existing VROM module, GCC ASan/UBSan PASS: synthetic .v64 cold/warm boot, pinned cache-only boot after removing ROM, wrong ROM, missing identity, oversized provider rejection. No fake runtime stubs; linker discards unused subsystem registration path for this targeted fixture. Updated complete P2.3 suite and source inventory for ARM64 validation; the complete suite, BananaOS SDK/QEMU, actual title providers and physical tests are still pending. No CI trigger, ROM or payload published. P2.10 remains not started.

### P2.3 donor structural ABI and NES message profiles (corrective review)

Reviewed the pinned MM donor `f0b6e1380337f01a6a3800872f70ccf4a5b6c4e8` (z64animation.h, z64path.h, z64bgcheck.h, message_data_fmt_nes.h) and OoT donor `2e5f586466b95fd64eb82914a1fc5e83e3de3f94` (animation.h, path.h, bgcheck.h, message_data_fmt.h). FlexSkeletonHeader nests SkeletonHeader: wire dListCount offset 8, native offset 16, native size 24, not 16. MM Path keeps additionalPathIndex and signed customValue; OoT padding is deterministically zeroed. Path reconstruction now requires an explicit family in C and Python. Collision relocation metadata no longer substitutes polygon count for an address; nonzero counts require backing pointers and native BgCamInfo must meet LP64 extent/alignment. Regular NES messages now use family-specific framing and skip control arguments; MM uses an 11-byte header and 0xBF end, not OoT's 0x02. JP/wide/staff profiles are not certified. Providers must regenerate affected declarations and change their reconstruction rules identity before consuming old structural caches.

Exact updated test_p2_3_recon_game.c compiled and executed with real runtime, hooks and memory modules, GCC and Clang, ASan/UBSan, -Wall -Wextra -Werror: PASS. Exact updated source_assets.py independently exercised with synthetic flex/path/collision/message bytes and malformed controls: PASS. Transcribed donor layouts compiled with freestanding AArch64 Clang static assertions: PASS (not donor game or BananaOS SDK execution). Previous cache, firstboot flow and C/Python cache parity executables rerun: PASS. Updated source-assets.py test expectations and added structural C suite to runtime-p2_3.py host/ARM64 loop. Complete source-assets.py ELF/static audit and complete SDK/QEMU suite not rerun in this environment. No ROM, private CI or hardware test. P2.3 remains open: scene-command native layout and audio tables need donor review, real title providers/relocation and generated-source closure remain unproven. P2.10 not started.
