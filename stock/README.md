# Заводская прошивка (в git не хранится)

| Файл | Откуда | sha256 |
|---|---|---|
| `2811_v506.download` | `https://api2.rongyuan.tech:3816/download/fw_upgrade_file/2811_v506` (скачан 2026-12-30) | `5e2c414980c706cd55a5342f8fb21464e5bdc25262165703f750ccdd839f6c21` |
| `2811_v506.inflated` | `zlib.decompress(raw, -15)` из файла выше | `722798716e3dd7aec2f9d598306e627fb02231923a1a510d1040b6a1ac6db31b` |

Версию и путь к файлу отдаёт `POST https://api2.rongyuan.tech:3816/api/v2/get_fw_version` с телом `{"dev_id":2811}`.
Облако хранит только последнюю версию — если там уже не v506, сверяйся с sha256 выше.
