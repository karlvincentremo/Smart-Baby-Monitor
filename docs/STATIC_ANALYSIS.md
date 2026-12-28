# Static analysis (28 December 2026)

Command: `pio check` (cppcheck, environment `rt_spark_f407zg`). Result: **passed**.

| High | Medium | Low |
|---|---|---|
| 0 | 0 | 53 |

| Low finding | Note |
|---|---|
| `cstyleCast` | C-style pointer casts, including casts that come from hardware register and HAL macros. |
| `unusedFunction` | Mostly false positives: the functions are used from other source files or passed to FreeRTOS. `Mic_ClipBusy` appears to be genuinely unused. |
| `constVariableReference` (`mic_probe.cpp:46`) | Minor cleanup, not yet changed. |
| `shadowVariable` (`sensor_probe.cpp:159-160`) | Local names repeat outer names. Not yet changed. |