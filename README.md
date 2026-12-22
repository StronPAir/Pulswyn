![Pulswyn](brand/wordmark.svg)

# Pulswyn

[По-русски](#по-русски) · [English](#english)



https://github.com/user-attachments/assets/f19b55f3-89a1-4c9e-a636-fcd0965bbb45



## По-русски

Мне хотелось запускать звуки в голосовом чате на Linux одной клавишей. В Pulswyn можно вырезать нужные пару секунд из записи, назначить горячую клавишу и выбрать, куда пойдёт звук — в наушники, в микрофон или сразу в оба.

Для пробы есть шесть коротких эффектов. Откройте каталог через `Ctrl+L`, чтобы найти другие звуки. Предпрослушивание идёт только на устройство вывода, так что можно спокойно перебрать варианты во время разговора.

Приложение написано на C++ и Qt 6, за маршрутизацию отвечает PipeWire. Для установки на Arch Linux и CachyOS см. [сборку и зависимости](#build-and-install). Подробности о пэдах, записи и настройках — в [руководстве](GUIDE.md).

## English

I built Pulswyn so I could play a sound in voice chat on Linux with a single keystroke. Trim a recording down to the bit you want, bind it to a key, then send it to your headphones, your mic, or both.

Start with the six included effects or press `Ctrl+L` to find more. You can listen to a clip through your headphones before deciding whether to play it for everyone else.

Pulswyn uses C++ and Qt 6 for the desktop app and PipeWire for audio routing. See [Build and install](#build-and-install) or [Contributing](CONTRIBUTING.md).

![Pulswyn playing an MP3](docs/gallery/playing.png)

## Discover

Open **Discover** with Ctrl+L. Search in English or Russian, choose a source, filter by duration, format or license, and switch between cards and a compact list. The star saves a favorite locally. Use **+** to add a licensed file or the row menu to save a copy. Select multiple rows with Ctrl or Shift. The download manager controls the destination, default category and concurrency.

With an empty search box, choose **For you** to rank results locally using favorites, recently played sounds and downloads. Weekly and monthly charts use Internet Archive statistics. The new arrivals view uses publication dates supplied by providers. Freesound results offer a similar-sounds search when a token is configured.

Click or drag on the decoded waveform to seek. MP3, WAV, Ogg, FLAC and AAC previews can start during transfer. Seeking takes effect after validation. If the preview and download URLs match, Pulswyn can import a fresh cached copy after checking it again.

![Live search results in Discover](docs/gallery/discover.png)

| Provider | Access | Files |
|---|---|---|
| [Wikimedia Commons](https://commons.wikimedia.org/) | Anonymous | Audio with license metadata |
| [UwUpad](https://uwupad.me/) | External browser | Sources → UwUpad opens the current query. Import downloaded audio through the same menu. |
| [Openverse](https://openverse.org/) | Anonymous | Files on supported hosts, including labeled Freesound MP3 preview copies |
| [Internet Archive](https://archive.org/) | Anonymous | One audio file per matching small public CC or public domain item. Metadata requests and downloads may time out |
| [Freesound](https://freesound.org/docs/api/) | Personal API token, experimental | Search and preview only. Original downloads require OAuth |

To enable Freesound, [request an API token](https://freesound.org/apiv2/apply/) and enter it under Discover → Sources and cache → Freesound, or set FREESOUND_API_KEY in the process environment. Optional key persistence uses secret-tool and a running Secret Service. Live token access has not been verified. Review the [API terms](https://freesound.org/docs/api/terms_of_use.html) before commercial use.

Downloads retain provider metadata. Check the original page and license for attribution, editing and redistribution rights. A listed license does not guarantee that the uploader holds all rights. Search terms go to enabled providers. History and favorites stay on the device. Network access can be disabled. Clearing the cache preserves library files.

Previews use a dedicated Qt audio output. Unsupported streaming formats fall back to validated local playback. The online importer accepts supported audio containers up to 64 MiB and 690 seconds. Check your system output routing if you share desktop audio.

## Local soundboard

- Organize clips with folders, tags, favorites and reusable pad pages. Import files, directories, JSON and SPL lists.
- Record, trim, fade, normalize and export a copy. Use the mixer to set voice, microphone effect and local monitor levels.
- Choose speakers, microphone or both. The PipeWire filter adds effects to capture streams connected to the selected microphone. **All compatible clients of that input may hear effects.** Check the routing before joining a call.
- Assign global shortcuts under Hyprland. The optional Push-to-Talk integration needs permission to use /dev/uinput. Application ducking uses PulseAudio compatibility.
- Select a theme, customize cards and wallpaper, import or export palettes, and tune motion profiles. Video backgrounds are muted. Reduced motion and power saving are available.

![Animation controls](docs/gallery/motion.png)

## Build and install

Use a C++20 compiler, CMake 3.22+, Ninja, Qt 6 Widgets, Network, Multimedia, Concurrent, XML and SVG, PipeWire, libpulse, xkbcommon and FFmpeg with ffprobe. The primary environment is CachyOS with Hyprland and Wayland. On Arch Linux install the dependencies with

```sh
sudo pacman -S --needed base-devel cmake ninja pkgconf qt6-base qt6-svg qt6-wayland qt6-multimedia-ffmpeg pipewire pipewire-pulse wireplumber libpulse libxkbcommon ffmpeg desktop-file-utils gtk-update-icon-cache espeak-ng libsecret
./build.sh
./install.sh
~/.local/bin/pulswyn
```

The build defaults to one job. When eSpeak NG is missing the build script attempts a local Arch package download for speech synthesis. A CMake-only build skips that step.

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 1
```

The installer replaces the previous executable under ~/.local, installs the launcher and preserves existing sounds. Fresh profiles include six original stereo effects (Bloom, Impact, Ricochet, Bubbles, Stumble and Lift). A deleted starter track stays deleted. Run ./uninstall.sh from the project directory to remove application files. The library and settings retain the SoundpadNative storage namespace. Back up referenced audio files alongside library.json.

The interface follows the system language and falls back to English. Choose Russian, English or System in Settings → General. Active sessions may defer a change until the next launch. Run pulswyn --help for CLI commands. Global shortcuts depend on Hyprland. Other compositors may only support in-app controls.

## Distribution

See [asset and dependency notices](NOTICES.md). Third-party audio and dependencies retain their respective licenses.
