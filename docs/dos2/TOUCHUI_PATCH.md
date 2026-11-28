# TouchUI.pak без setup: обновление на телефоне (28.11)

Хозяин 28.11: игроки не должны перезапускать setup на ПК ради правок интерфейса (сундук #17 и дальше), и пак должен приводиться к
актуальному с любого старого состояния (0.3.0 … 0.3.5) или вообще без пака.

## Как устроено
- **Почему не кладём пак в APK.** В `TouchUI.pak` фильмы интерфейса, переделанные из `Game.pak` Larian (и `dmtouch_1.json` из
  `Engine.pak`). Файлы Larian мы не раздаём — пак собирает setup из копии игрока.
- **Что кладём.** `assets/touchui-patch.bin` — набор разниц: для каждого файла пака — из каких оригиналов Larian он сделан (1–4 файла
  `Game.pak` / `Engine.pak`, проверка: длина + CRC-32 распакованных байт) и разница от них (COPY кусков оригиналов, ADD — наши байты: код,
  раскладка, наша графика). Формат — в шапке `tools/dos2_touchui_delta.py`.
- **На телефоне** (`dm/android/dos2_touchui_patch.h`, вызывается из `jni_android.c` перед проверкой файлов): каждый файл пака игрока
  сравнивается по длине и CRC-32 распакованных байт (SWF — после inflate). Совпал — остаётся как лежит на диске. Не совпал / нет —
  собирается из оригиналов игрока + разницы, результат сверяется по CRC-32, SWF сжимается обратно (CWS, zlib 9), запись — один LZ4-блок из
  литералов (движок читает его как обычный LZ4). Новый пак пишется в `TouchUI.pak.tmp`, читается обратно, затем подменяет старый; старый
  остаётся `TouchUI.pak.prev`. Любая ошибка — старый пак не трогается, строка `[touchui-patch]` в логе. `files/touchui-patch.ok` (CRC набора +
  размер и время пака) — следующий старт ничего не проверяет. `DM_TOUCHUI_PATCH=0` — выключить (только для сравнения).
- **Байтов Larian в наборе нет:** `build` ищет каждый ADD-кусок от 32 байт (не однообразный) во всех фильмах GUI `Game.pak` и профилях
  `Engine.pak`; найденный кусок называет ещё один оригинал-источник, разница пересчитывается; остался — FAIL.

## Сборка набора (каждый раз, когда меняется `TouchUI.pak`)
```
python -I tools/dos2_touchui_pak.py touch --out <dir>                        # пак, как у setup
python -I tools/dos2_touchui_delta.py build <dir>/TouchUI.pak dm/android/dos2/touchui-patch.bin
python -I tools/dos2_touchui_delta.py apply dm/android/dos2/touchui-patch.bin <romfs/Data> <старый пак | -> <новый>   # Python-версия алгоритма телефона
python -I tools/dos2_touchui_delta.py verify <dir>/TouchUI.pak <новый>       # файлы равны распакованными
```
`tools/build_apk.ps1` кладёт `dm/android/dos2/touchui-patch.bin` в assets, `DmActivity.dos2PipeSeed` копирует его в `files/`.
Хост-тест C-кода: `dm/android/tests/t_touchui_patch.c` (на реальных паках, два запуска: второй ничего не делает).
