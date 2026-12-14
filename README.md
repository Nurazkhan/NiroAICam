<a id="top"></a>

<div align="center" >



## 📸 Niro AI camera 
by *Naizagai Lab* ⚡ 

<img src="images/logo.png?width=100" alt="Description" width="50" style="border-radius: 12px;">

###### Или просто ИИ шпора с камерой

![ESP32-S3](https://img.shields.io/badge/ESP32--S3-N16R8-E7352C?style=for-the-badge&logo=espressif&logoColor=white)
![Arduino IDE](https://img.shields.io/badge/Arduino_IDE-00979D?style=for-the-badge&logo=arduino&logoColor=white)
![Display](https://img.shields.io/badge/Display-ST7789_1.47%22-007ACC?style=for-the-badge)
![Camera](https://img.shields.io/badge/Camera-OV5640-2EA44F?style=for-the-badge)

</div>

> [!WARNING]
> Проект только в ознакомительных целях, и автор не несет никакой ответственности за ваши действия! Списывать плохо!

<p align="center">
  <img src="images/backview.png" alt="aicam" width="550">
</p>

Demo в тиктоке: https://vt.tiktok.com/ZSGARN8sC/

---

## 📑 Оглавление
- [📦 Компоненты](#components)
  - [1. ESP32 S3 N16R8](#comp-esp32)
  - [2. Дисплей ST7789 1.47"](#comp-display)
  - [3. Кнопки](#comp-buttons)
  - [4. LiPo 3.7В аккумулятор](#comp-lipo)
  - [5. JST разъем с проводом](#comp-jst)
  - [6. Зарядка](#comp-charger)
- [🔌 Схема](#scheme)
- [💻 Прошивка](#firmware)

---

<a id="components"></a>
## 📦 Компоненты

<a id="comp-esp32"></a>
### 1. 🧠 ESP32 S3 N16R8 с портом для камеры!

**На что обращать внимание:**
- Берите именно S3 — это очень мощная модель, и N16R8 означает 16 МБ Flash-памяти и 8 МБ PSRAM. Нам это нужно, чтобы отправлять и сохранять фото.
- Берите с портом для камеры или с камерой вместе, желательно OV5640 — это на 5 мегапикселей, так что даже мелкий текст разберет.

**🛒 Где купить:** [OZON](https://ozon.ru/t/sXiyIfs)  
Примерно за 600–800р норм цена за комплект с камерой.

<img src="images/esp32s3.png" alt="ESP32 S3 N16R8" width="320">

---

<a id="comp-display"></a>
### 2. 🖥️ Дисплей ST7789 1.47" TFT SPI 172x320px

**На что обращать внимание:**
- В целом любой TFT SPI дисплей пойдет, но просто данный дисплей довольно точный и маленький.
- 1.47" TFT SPI — самое то.

**🛒 Где купить:** [OZON](https://ozon.ru/t/n69QFnl)  
Примерно за 200–300р норм цена.

<img src="images/display.png" alt="ST7789 1.47 Display" width="320">

---

<a id="comp-buttons"></a>
### 3. 🔘 Кнопки

**На что обращать внимание:**
- Любые кнопки сойдут, но я предпочитаю такие бесшумные и мягкие.

**🛒 Где купить:** [Ali](https://ali.click/ysmao14)  
Примерно за 100р за 20 штук.

<img src="images/buttons.png" alt="Buttons" width="320">

---

<a id="comp-lipo"></a>
### 4. 🔋 LiPo 3.7В аккумулятор с JST 2.54mm

**На что обращать внимание:**
- JST разъем можно купить отдельно и просто припаять.
- Берите не слишком большой, чтобы вмещался как один проект — 500–1200mAh самое то.

Примерно за 100р за 1 штуку.

<img src="images/Lipo.png" alt="LiPo Battery" width="320">

---

<a id="comp-jst"></a>
### 5. 🔌 JST разъем с проводом

**На что обращать внимание:**
- Смотрите, чтобы совпадало с аккумулятором.

<img src="images/jst.png" alt="JST Connector" width="320">

---

<a id="comp-charger"></a>
### 6. ⚡ Зарядка

**На что обращать внимание:**
- Она будет стоять отдельно от шпоры, так чтобы мы могли снять аккум и зарядить.
- Самый популярный вариант — TP4056, но можно найти и получше.
- Тоже лучше припаять JST провода на разъемы `BAT+` `BAT-`, чтобы легче заряжать.

<img src="images/tp4056.png" alt="TP4056 Charger" width="320">

<p align="right"><a href="#top">⬆️ Наверх</a></p>

---

<a id="scheme"></a>
## 🔌 Схема

<p align="center">
  <img src="images/scheme1.png" alt="scheme1" width="600">
</p>

| Компонент | Пин | Подключение к ESP32-S3 | Примечания |
| :--- | :--- | :--- | :--- |
| **Дисплей 1.47" ST7789P3 TFT** | `VCC` | `3V3` | Никогда не подключать к 5V |
| | `GND` | `GND` | Общая земля |
| | `SCL` (SCK) | `GPIO 21` | Аппаратный тактовый сигнал SPI |
| | `SDA` (MOSI) | `GPIO 47` | Аппаратная линия данных SPI |
| | `RES` (RST) | `GPIO 42` | Сброс дисплея |
| | `DC` | `GPIO 41` | Данные / Команда |
| | `CS` | `GPIO 14` | Выбор чипа (Chip Select) |
| | `BLK` (BL) | `GPIO 48` (или `3V3`) | PWM-регулировка яркости (`GPIO 48` используется также встроенным RGB-светодиодом; если хотите использовать этот светодиод, подключите `BLK` напрямую к `3V3`) |
| **Кнопка 1** | Один контакт | `GPIO 1` | Второй контакт на `GND` (`INPUT_PULLUP`) |
| **Кнопка 2** | Один контакт | `GPIO 2` | Второй контакт на `GND` (`INPUT_PULLUP`) |
| **Кнопка 3** | Один контакт | `GPIO 3` | Второй контакт на `GND` (`INPUT_PULLUP`) |
| **JST GND** | Один контакт | `GND` | JST разъем входит только с одной стороны, проверьте, какой из них будет `-` |
| **JST BAT+** | Один контакт | `5V` | `+` аккума на `5V` (метод рабочий), но лучше потом поменять. |

<p align="right"><a href="#top">⬆️ Наверх</a></p>

---

<a id="firmware"></a>
## 💻 Прошивка

> [!NOTE]
> Сделано с ИИ Antigravity Neon, так что не бойтесь менять его с ним.

1. Скачиваете папку `CODE` и открываете **Arduino IDE**.
2. Нужно будет загрузить 2 библиотеки: `ARDUINO_JSON` и `GFX library for arduino`.
3. Выбираете board `ESP32S3 Dev Module`.
4. Меняете в `Tools -> Flash Size` на `16MB`, `Partition Scheme`: `"16M Flash (3MB APP/9.9MB FATFS)"` и `PSRAM -> OPI PSRAM`.
5. Добавьте свой API ключ и ссылку на provider. Можете удалить то, что стоит сейчас, и раскомментить openrouter — там тоже есть бесплатные модели.

> [!TIP]
> Если вы новичок, желательно использовать ИИ, чтобы он объяснил, как лучше вам это сделать. Вы можете добавить так свои функции и своего ИИ.

Промпт чтобы сделать такую же прошивку - [prompt](Prompt.txt)

---

Пользуйтесь на здоровье!

<p align="right"><a href="#top">⬆️ Наверх</a></p>