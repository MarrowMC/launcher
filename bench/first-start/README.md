# Video settings of a first start

What Minecraft 26.4.1 does with its own settings on a first start, and with those `launcher/own_settings.blood` writes.

| Arm | Settings |
| --- | --- |
| `vanilla` | Minecraft's own: Fancy, 16 chunks to see, 12 to simulate, VSync, 120 FPS at most |
| `vanilla-uncapped` | The same without VSync and without a limit, to tell what the limit alone does |
| `full` | For a strong card: Fancy, 12 and 10 chunks, no VSync, no limit |
| `light` | For the others: Minecraft's own Fast, no VSync, no limit |

Every run is a new game folder with the settings of its arm and a world of a fixed seed that has no terrain yet. It joins the world, waits until the chunks in sight are there, turns the view by 30 degrees a second for 15 seconds and measures every frame. 1920x1080, 6144 MB for the game, no window, no sound.

## How to run it

1. `bench-probe.jar` is `host/probe` of MarrowMC/marrow at `6b9f918`, built with the launcher's Java.
2. `world.blood` writes the world. It is a program in the workspace of MarrowMC/marrow with the package `launcher` there as its dependency: `worldgen DIR/saves/bench`.
3. `python run.py --games GAMES --marrow RUNTIME --probe bench-probe.jar --work DIR --out raw.jsonl --runs 8 --minutes 110`
4. `python summary.py raw.jsonl`

`GAMES` and `RUNTIME` are `games` and `runtimes/0.3.22` of the launcher's folder.

## The files

- `raw.jsonl`: the numbers to go by. A run began only when no other game ran and the processor was at most 60% busy with other work. The arms took turns in going first. Rounds 1 to 8 have every arm but where time ran out; from round 9 on there is only `light`, because other games had run during most of its earlier runs.
- `raw-busy.jsonl`: an earlier try without the 60% rule, on a computer that was up to 100% busy. It is kept for completeness and is not in the results.

`cpu_before` and `cpu_during` say how busy the processor was, `other_games` how many other games ran at some time during the run. `summary.py` leaves those runs out. `frame_us` is every frame in microseconds and `options_after` the settings Minecraft wrote back.

## Results

Median (smallest to largest) of the runs without another game, on a GeForce RTX 3070 with 8 GB, 24 threads and Windows 11.

| | vanilla (n=6) | vanilla-uncapped (n=5) | full (n=5) | light (n=6) |
|---|---|---|---|---|
| Average FPS | 61 (57 to 63) | 116 (82 to 253) | 161 (131 to 253) | 333 (234 to 359) |
| 1% low FPS | 24 (22 to 32) | 58 (32 to 132) | 82 (67 to 116) | 161 (110 to 186) |
| Median frame, ms | 10.69 (9.79 to 16.35) | 8.03 (3.63 to 10.92) | 5.79 (3.58 to 7.33) | 2.65 (2.46 to 4.05) |
| 99th percentile frame, ms | 41.26 (31.18 to 45.78) | 17.12 (7.56 to 31.67) | 12.14 (8.60 to 14.85) | 6.24 (5.38 to 9.10) |
| Until the chunks in sight are there, s | 12.5 (11.1 to 14.3) | 11.6 (8.3 to 14.0) | 7.3 (7.3 to 10.6) | 4.0 (3.7 to 5.0) |
| Start to in the world, s | 18.3 (14.9 to 21.7) | 18.1 (17.2 to 22.1) | 17.1 (16.3 to 20.0) | 16.3 (15.6 to 19.0) |
| Chunks loaded | 1057 (1057 to 1057) | 1057 (1057 to 1057) | 637 (637 to 637) | 329 (329 to 329) |
| Peak memory of the process, MB | 5189 (4961 to 5397) | 5063 (4943 to 5487) | 4826 (4585 to 5001) | 4695 (4643 to 4932) |

36 runs, 14 left out: failed, or another game ran at the same time.

- `full` against `vanilla`: every run of `full` was faster and had its chunks sooner than any run of `vanilla`.
- `full` against `vanilla-uncapped`: the medians are better, but the ranges overlap. Most of what `full` gains in FPS may come from lifting VSync and the limit, not from the shorter distances.
- `light` looks less far (8 chunks) and has simpler graphics, so its numbers are not the same picture drawn faster. It was also mostly measured after the other arms, when the computer was less busy, and on this strong card, not on the kind it is meant for.
- The time to start the game is the same within the noise.
- The computer did other work all along, which probably explains much of the wide ranges.
