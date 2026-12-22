# Contributing

Build with ./build.sh. Keep audio callbacks free of network and filesystem work. Test with disposable profiles and isolated PipeWire servers.

| Command | Scope |
|---|---|
| bash tests/check.sh | Routing, gain, clipping, voice blocking and delay |
| bash tests/multi.sh | Two capture sources |
| bash tests/visual.sh | Offscreen rendering, playback and scaling |
| bash tests/catalog.sh | Offline catalog fixtures |
| bash tests/features.sh | Library actions, speech and local web import |
| bash tests/studio.sh | Recording and editing |
| python tests/remote.py | CLI and Unix socket |
| python tests/library.py | Import and persistence |
| bash tests/live.sh | Optional real searches and downloads after visual.sh |

Tests use Python, NumPy, Qt Test, librsvg and FFmpeg. Live tests additionally use D-Bus, WirePlumber and pipewire-pulse. See tests/providers.cpp for transport checks. Keep logs, recordings, keys, local paths and backups out of source control.

Qt modules, FFmpeg codecs, PipeWire, PulseAudio, xkbcommon and eSpeak NG have separate terms. Check package notices and source obligations before redistributing binaries. Fonts come from the system.
