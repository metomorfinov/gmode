# gmode

Менеджер модов Geode для Geometry Dash, который работает через VPN и не виснет. Моды берутся с официальных серверов Geode, а в игре их загружает сам Geode.

## Запуск

```powershell
cd E:\gmode\manager
cargo build --release
.\target\release\gmode.exe
```

- **Каталог**: поиск, сортировка, кнопка «Установить». Обязательные зависимости ставятся сами.
- **Установленные**: «Обновить», если на сервере вышла новая версия (сравнивается sha256 файла), и «Удалить».
- **Настройки**: прокси и папка игры. Если оставить пустыми, всё определяется само: прокси берётся из `HTTPS_PROXY` или системного прокси (VPN-клиент), игра ищется через Steam.
- Пока Geometry Dash открыта, ставить и удалять моды нельзя.

## Диагностика

```powershell
.\target\release\gmode.exe --check | Out-Host
.\target\release\gmode.exe --install geode.node-ids | Out-Host
```

`| Out-Host` нужен для release-сборки: у неё нет своей консоли.

Кэш и настройки лежат в `%LOCALAPPDATA%\gmode`.
