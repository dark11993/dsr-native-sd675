# Adreno 612 / SD675 A/B runs (branch ab-test/adreno612-diag, baseline = preset v9)

## Rules for every run
- Same save, same scene. About 3 minutes per run, counted after warm-up. Let the phone cool between runs.
- Edit `settings.txt` by hand. The `device_profile_applied = sd675v9` marker stays, so the profile does not overwrite edits.
- Keep `ab_log = 1` in all runs so the logging cost is the same everywhere. It is 0 (off) unless set.
- Change one group at a time, then put the v9 value back.

## Test order
| # | settings.txt change from v9 | Compare |
|---|---|---|
| 1 | `ab_log = 1` only (baseline; patches 1, 2, 6) | `render pass path:`, render size (expect 456x256), `GPU time by pass`, `colour stores`, `barriers` |
| 2 | `prepass_small = 0`, `skip_prepass = 1` | `depth only` pass ms against the `+depth` pass ms, frame ms |
| 3 | `split_submit = 0`, then `2`, then `1` (v9) | splits per 10 s, GPU ms, frame pacing |
| 4 | `fsr_sharpness = 0` | `FSR 1 RCAS` pass gone (about 1 ms), picture |
| 5 | `vs_taint = 1` | first the picture: the equal-depth fade of a dying character must be intact; only then vertex pass ms |
| 6 | `split_submit = 1`, `split_draws = 256`, `split_max = 8` | whether `vkQueueSubmit failed: -4` still occurs; `submit history` lines |

## Notes
- **Run 5 warm-up:** the translated shader cache (`shaders_spirv.bin`) carries flag bits for `relaxed_fp` (2) and
  `vs_taint` (4). A flag change empties the file, so stale SPIR-V is never loaded, but the next session translates and
  compiles again. Warm up before measuring, and again after switching back.
- **Splits:** defaults `split_draws = 300`, `split_max = 2` are the v9 constants. 256 is only a test value for run 6. It is
  not a hard cap on draws per submission: a list is split only at a render-target change, so one long pass stays whole.
  With 4 slots, a split is also skipped while the next slot's work has not finished, so `split_max = 8` is rarely reached.
- **Run 6 length:** the fault was seen about once per session. A 3-minute run without it proves nothing; repeat over
  several longer sessions.
- **Submit history** is printed when `vkQueueSubmit` fails, or when a submission's progress marker was not written
  (at most 3 times, 60 s apart). `stream_bytes` is the recorder's queued command bytes, not the Vulkan command buffer size.
- **Colour stores** are an estimate (4 bytes per texel; a reader that bypasses `Transition()` would count as unread).
- **Barrier audit** counts `Transition()` and separate-clear barriers, not pass-end or vertex-read barriers.
- **GMEM bin count** is not available from this code or a Vulkan query; it needs Snapdragon Profiler.

## Barriers on Adreno (unchanged in this branch)
`Transition()` returns early when the layout already matches. Otherwise `RawBarrier` uses ALL_COMMANDS for source and
destination stages (narrower destination stages only with `mali_barriers`).
