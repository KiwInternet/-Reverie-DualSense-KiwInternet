# Reverie DualSense

Меняет подсказки PlayStation на значки DualSense. Работает отдельно от коопа. Значки создаются из файлов вашей игры.

[Скачать для Windows](https://github.com/KiwInternet/Reverie-DualSense/releases/download/v1.0.0/Reverie-DualSense-Windows.zip) · [Все версии](https://github.com/KiwInternet/Reverie-DualSense/releases)

Trails into Reverie 1.1.5 · Windows x64

## Установка

1. Закройте игру и распакуйте архив в её корневую папку. Рядом с `bin` и `data` появятся `Reverie-DualSense.exe` и папка `DualSense`.
2. Запустите `Reverie-DualSense.exe` и подтвердите установку.
3. В настройках игры выберите подсказки PlayStation.

## Как вернуть прежние кнопки

Закройте игру и снова запустите `Reverie-DualSense.exe`. Установщик предложит восстановить прежние файлы. Сохраните папку `Reverie-DualSense-Backup` до отката.

Установщик меняет только `I_SYSTEM.pkg` и `I_PH3.pkg` в `data/asset/D3D11`. Если эти файлы изменил другой мод, автоматический откат остановится. Перед обновлением русификатора лучше вернуть прежние кнопки.

## Сборка из исходников

Запустите `./build.ps1 -ZigPath C:\Tools\zig\zig.exe` в PowerShell. Нужны Zig 0.17.1 и .NET Framework 4.8. Результат появится в `release`. Для чтения BC7 используется [bcdec](src/vendor/LICENSE.txt).
