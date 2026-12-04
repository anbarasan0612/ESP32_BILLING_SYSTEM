# ESP32 Thermal POS Billing System (ESC/POS)

A lightweight, offline Point-of-Sale (POS) billing system powered by an **ESP32** and a **58mm RP203 (or compatible) ESC/POS TTL thermal printer**. 

The ESP32 creates its own standalone Wi-Fi hotspot with a captive portal—no internet connection, external router, or mobile app installation required. Simply connect via any smartphone, tablet, or laptop browser to manage products, customize receipts, preview bills in real time, and print instantly.

---

## ✨ Features

* **100% Offline Operation:** Runs in Wi-Fi Access Point (AP) mode with a built-in DNS captive portal (`http://192.168.4.1`).
* **Product Catalog Management:** Add, edit, and delete items with persistent storage on the ESP32's internal flash (`LittleFS`).
* **Fast Billing Interface:** Tap products to add them to the cart, adjust quantities, override prices/names on the fly, apply discounts, and select payment modes.
* **Live Receipt Preview:** Renders an exact character-accurate preview of the physical receipt on your screen before printing.
* **Customizable Store Settings:** Configure shop name, address, phone number, email, Tax/GST ID, tax percentage, currency symbol, bill prefix, receipt footer, paper character width, and printer baud rate.
* **Automatic Bill Numbering:** Increments invoice numbers automatically after each print.

---

## 🛠️ Hardware Requirements

1. **ESP32 Development Board** (ESP32-WROOM-32 or similar)
2. **58mm Embedded Thermal Printer** with TTL Serial interface (e.g., RP203, CSN-A2)
3. **External Power Supply:** `5V–9V DC` (minimum `2A`) dedicated to the thermal printer
4. Jumper wires

---

## 🔌 Wiring Diagram

> **⚠️ Important:** Do **NOT** power the thermal printer from the ESP32's `5V` or `3.3V` pins. Thermal print heads draw high current spikes that will brown-out or damage the ESP32. Always use a separate power supply for the printer while sharing a common ground (`GND`).

| ESP32 Pin | Thermal Printer Pin | Notes |
| :--- | :--- | :--- |
| **GPIO 17 (TX2)** | **RX** (Data In) | Sends ESC/POS commands to the printer |
| **GPIO 16 (RX2)** | **TX** (Data Out) | Optional (not used for printing) |
| **GND** | **GND** | **Required:** Must share a common ground |
| *External PSU (+)* | **VCC / VH** | `5V–9V, >= 2A` dedicated power supply |
| *External PSU (-)* | **GND** | Connected to common ground |

*Tip: To check your printer's default baud rate (usually `9600` or `19200`), hold down the **FEED** button while powering on the printer to print a hardware self-test page.*

---

## 💻 Software & Dependencies

### 1. Arduino IDE Setup
* Install the **ESP32 Board Package** via the Arduino Boards Manager.
* Install the following library via the **Arduino Library Manager**:
  * **ArduinoJson** by *Benoit Blanchon* (**Version 7.x**)
* *(Built-in libraries used: `WiFi`, `WebServer`, `DNSServer`, `LittleFS`)*

### 2. Project Structure
Ensure your sketch folder contains both the main `.ino` file and the web frontend header:
```text
ESP32_Billing_POS/
├── ESP32_Billing_POS.ino
└── index_html.h
```

### 3. Configuration
Before uploading, you can customize the default Wi-Fi credentials and pins at the top of the `.ino` file:
```cpp
#define AP_SSID          "BillingPOS"
#define AP_PASS          "12345678"      // Minimum 8 characters
#define PRINTER_RX_PIN   16
#define PRINTER_TX_PIN   17
#define LINE_DELAY_MS    40              // Increase if characters are dropped during long prints
```

---

## 🚀 Usage Guide

1. **Power Up:** Connect the ESP32 and the thermal printer to their power sources.
2. **Connect to Wi-Fi:** On your phone or computer, connect to the Wi-Fi network **`BillingPOS`** using the password **`12345678`**.
3. **Open the Web App:** Most phones will automatically open the captive portal login screen. If not, open any browser and navigate to:
   ```text
   http://192.168.4.1
   ```
4. **Configure Shop Details:** Open the settings section in the web UI to set your shop name, address, tax rate, and printer baud rate (`9600` or `19200`), then run a **Test Print**.
5. **Start Billing:** Tap products to build a bill, check the live preview, and hit **Print**.

---

## 📡 API Endpoints

For developers looking to extend or customize the frontend (`index_html.h`):

| Method | Endpoint | Description |
| :--- | :--- | :--- |
| `GET` | `/` | Serves the main POS web interface |
| `GET` | `/api/data` | Fetches saved company settings and product list |
| `POST` | `/api/company` | Saves shop details, tax settings, and printer config |
| `POST` | `/api/products` | Saves the updated JSON array of products |
| `POST` | `/api/preview` | Returns formatted receipt lines for the on-screen preview |
| `POST` | `/api/print` | Prints the receipt via ESC/POS and increments the bill counter |
| `POST` | `/api/test` | Prints a sample receipt to verify printer alignment and baud rate |
