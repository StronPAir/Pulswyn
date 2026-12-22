# Pulswyn · материалы и зависимости

Этот файл не выдаёт разрешения на распространение проекта. Указание CC0 в AppStream относится к метаданным.

## Ресурсы

Шесть эффектов в sounds/ синтезированы специально для Pulswyn без сторонних записей и семплов. Контуры 32 значков в icons/ нарисованы для Pulswyn. Пользовательские библиотеки, скачанные файлы и кэш не входят в дистрибутив.

## Стороннее аудио

У каждой записи проверяйте страницу оригинала. Сохраняйте название, автора, ссылку на источник, лицензию и её версию, отмечайте изменения. Для CC BY требуется указание авторства, SA задаёт условия распространения переработок, NC ограничивает коммерческое использование, ND ограничивает распространение переработок. CC0 отличается от неизвестной лицензии. [Условия Creative Commons](https://creativecommons.org/cc-licenses/). У UwUpad нет общей лицензии для всех звуков. При ручном импорте приложение не получает сведения со страницы. Сохраните их отдельно.

## Компоненты Linux

Приложение использует установленные в системе Qt 6 (Core, Widgets, Network, Concurrent, XML, SVG, Multimedia), PipeWire, libpulse, libxkbcommon и FFmpeg. Системные библиотеки предоставляются пакетами дистрибутива. Условия зависят от сборки. См. [Qt](https://www.qt.io/development/open-source-lgpl-obligations), [FFmpeg](https://ffmpeg.org/legal.html), файлы пакетов в /usr/share/licenses и вывод ffmpeg -L. Необходимые уведомления для PipeWire и libxkbcommon доступны в /usr/share/licenses/libpipewire/COPYING и /usr/share/licenses/libxkbcommon/LICENSE на Arch Linux.

Локальная установка может дополнительно использовать eSpeak NG, Sonic и pcaudiolib, полученные из Arch Linux при сборке. Для распространяемого пакета используйте системные зависимости. Не включайте локальный каталог build/speech и его бинарные файлы в архив исходников. [Исходники eSpeak NG](https://github.com/espeak-ng/espeak-ng), [Sonic](https://github.com/waywardgeek/sonic), [pcaudiolib](https://github.com/espeak-ng/pcaudiolib).
