/*
 * ESP32 Billing System  +  RP203 (58mm ESC/POS TTL) Thermal Printer
 * ------------------------------------------------------------------
 *  - ESP32 creates its own WiFi hotspot (AP mode), no internet needed
 *  - Open  http://192.168.4.1  (the page also pops up automatically on most phones)
 *  - Add / Edit / Delete products
 *  - Tap a product to add it to the bill, change qty / price / name, remove lines
 *  - Edit company details (name, address, phone, GSTIN, footer, tax, paper width...)
 *  - Live preview of the physical bill, then print
 *
 * LIBRARIES (Arduino Library Manager):
 *      ArduinoJson  by Benoit Blanchon   (version 7.x)
 *  Everything else (WiFi, WebServer, DNSServer, LittleFS) is built into the ESP32 core.
 *
 * WIRING (printer TTL / serial):
 *      ESP32 GPIO17 (TX2)  ->  Printer RX
 *      ESP32 GPIO16 (RX2)  <-  Printer TX   (optional, not used for printing)
 *      ESP32 GND           ->  Printer GND  (MUST be common ground)
 *      Printer power       ->  its own 5V-9V supply, 2A or more (do NOT power it from ESP32)
 *
 *  Printer baud rate: usually 9600 (some are 19200). Hold the FEED button while
 *  powering the printer on to print its self-test page, it shows the baud rate.
 */

#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <LittleFS.h>
#include <ArduinoJson.h>
#include <vector>
#include <initializer_list>
#include "index_html.h"

class BillOut;   // forward declaration (needed by Arduino auto-prototypes)

// ---------------- USER SETTINGS ----------------
#define AP_SSID          "BillingPOS"
#define AP_PASS          "12345678"      // at least 8 characters
#define PRINTER_RX_PIN   16
#define PRINTER_TX_PIN   17
#define LINE_DELAY_MS    40              // pause after each printed line (increase if text is lost)
// -----------------------------------------------

WebServer server(80);
DNSServer dns;
JsonDocument companyDoc;
JsonDocument productsDoc;

// =====================================================================
//  WEB PAGE
// =====================================================================
// (HTML page is in index_html.h)

// =====================================================================
//  STORAGE HELPERS
// =====================================================================
bool loadJson(const char* path, JsonDocument& doc) {
  File f = LittleFS.open(path, "r");
  if (!f) return false;
  DeserializationError e = deserializeJson(doc, f);
  f.close();
  return e == DeserializationError::Ok;
}
bool saveJson(const char* path, JsonDocument& doc) {
  File f = LittleFS.open(path, "w");
  if (!f) return false;
  serializeJson(doc, f);
  f.close();
  return true;
}

String csd(const char* k, const char* d) { const char* v = companyDoc[k] | d; return String(v); }
String cs(const char* k)                 { return csd(k, ""); }
int    ci(const char* k, int d)             { return companyDoc[k] | d; }
double cd(const char* k, double d)          { return companyDoc[k] | d; }

void defS(const char* k, const char* v) { if (companyDoc[k].isNull()) companyDoc[k] = v; }
void defN(const char* k, double v)      { if (companyDoc[k].isNull()) companyDoc[k] = v; }

void ensureCompanyDefaults() {
  defS("name", "MY SHOP");
  defS("address", "123 Main Street\nSivakasi - 626123");
  defS("phone", "9876543210");
  defS("email", "");
  defS("taxId", "");
  defS("footer", "Thank you! Visit again");
  defS("currency", "Rs.");
  defS("taxName", "GST");
  defS("prefix", "");
  defN("taxPercent", 0);
  defN("nextBill", 1);
  defN("feed", 4);
  defN("width", 32);
  defN("baud", 9600);
}

void startPrinter() {
  Serial2.end();
  Serial2.begin(ci("baud", 9600), SERIAL_8N1, PRINTER_RX_PIN, PRINTER_TX_PIN);
}

// =====================================================================
//  BILL LAYOUT  (same code feeds the printer and the web preview)
// =====================================================================
class BillOut {
public:
  virtual void line(const String& s, bool big = false, bool bold = false) = 0;
  virtual void feed(int n) {}
};

static void pw(std::initializer_list<uint8_t> b) { for (auto x : b) Serial2.write(x); }

class PrinterOut : public BillOut {
public:
  void begin() { pw({0x1B, '@'}); delay(100); }          // ESC @  (initialize)
  void line(const String& s, bool big, bool bold) override {
    if (bold) pw({0x1B, 'E', 1});                         // bold on
    if (big)  pw({0x1D, '!', 0x11});                      // double width + height
    Serial2.print(s);
    Serial2.write('\n');
    if (big)  pw({0x1D, '!', 0x00});
    if (bold) pw({0x1B, 'E', 0});
    delay(LINE_DELAY_MS);
  }
  void feed(int n) override { if (n > 0) pw({0x1B, 'd', (uint8_t)n}); delay(200); }
};

class PreviewOut : public BillOut {
public:
  JsonArray arr;
  void line(const String& s, bool big, bool bold) override {
    JsonObject o = arr.add<JsonObject>();
    o["t"] = s; o["big"] = big; o["b"] = bold;
  }
};

String clean(const char* in) {                // printers only understand plain ASCII
  String o;
  for (const char* p = in; *p; p++) {
    unsigned char c = *p;
    if (c >= 32 && c < 127) o += (char)c;
    else if (c == '\t') o += ' ';
    else if (c >= 0xC0) o += '?';             // start of a multi-byte character
  }
  return o;
}
String rep(char c, int n) { String s; for (int i = 0; i < n; i++) s += c; return s; }
String money(double v)    { return String(v, 2); }
double r2(double v)       { return round(v * 100.0) / 100.0; }
String qtyStr(double q) {
  if (fabs(q - round(q)) < 0.0005) return String((long)round(q));
  String s = String(q, 3);
  while (s.endsWith("0")) s.remove(s.length() - 1);
  return s;
}
String lr(String l, const String& r, int w) {          // left text ... right text
  int space = w - (int)r.length() - 1;
  if (space < 1) space = 1;
  if ((int)l.length() > space) l = l.substring(0, space);
  int pad = w - (int)l.length() - (int)r.length();
  if (pad < 1) pad = 1;
  return l + rep(' ', pad) + r;
}
std::vector<String> wrapText(String s, int w) {
  std::vector<String> out;
  s.trim();
  while (s.length() > 0) {
    if ((int)s.length() <= w) { out.push_back(s); break; }
    int cut = s.lastIndexOf(' ', w);
    if (cut <= 0) cut = w;
    out.push_back(s.substring(0, cut));
    s = s.substring(cut);
    s.trim();
  }
  if (out.empty()) out.push_back("");
  return out;
}
void centerBlock(BillOut& o, const String& text, int W, bool big, bool bold) {
  int cw = big ? W / 2 : W;
  int start = 0;
  while (true) {
    int nl = text.indexOf('\n', start);
    String ln = (nl < 0) ? text.substring(start) : text.substring(start, nl);
    ln.trim();
    if (ln.length() > 0) {
      for (auto& part : wrapText(ln, cw)) {
        int pad = (cw - (int)part.length()) / 2;
        if (pad < 0) pad = 0;
        o.line(rep(' ', pad) + part, big, bold);
      }
    }
    if (nl < 0) break;
    start = nl + 1;
  }
}

void renderBill(JsonDocument& bill, BillOut& o, const String& billNo) {
  int W = constrain(ci("width", 32), 16, 64);
  String cur = clean(csd("currency", "Rs.").c_str());
  String sepD = rep('-', W), sepE = rep('=', W);

  // ---------- HEADER (company info) ----------
  centerBlock(o, clean(csd("name", "MY SHOP").c_str()), W, true, true);
  centerBlock(o, clean(cs("address").c_str()), W, false, false);
  String ph = cs("phone");   if (ph.length())  centerBlock(o, "Ph: " + clean(ph.c_str()), W, false, false);
  String em = cs("email");   if (em.length())  centerBlock(o, clean(em.c_str()), W, false, false);
  String tx = cs("taxId");   if (tx.length())  centerBlock(o, clean(tx.c_str()), W, false, false);
  o.line(sepD);

  // ---------- BILL INFO ----------
  o.line("Bill No: " + clean(billNo.c_str()));
  String dt = clean(bill["dt"] | "");
  if (dt.length()) o.line("Date   : " + dt);
  String cust = clean(bill["customer"] | "");
  if (cust.length()) o.line("Cust   : " + cust.substring(0, W - 9));
  o.line(sepD);

  // ---------- ITEMS ----------
  o.line(lr("Item", "", W));
  o.line(lr("Qty x Rate", "Amount", W));
  o.line(sepD);

  int n = 0; double totQty = 0, sub = 0;
  for (JsonObject it : bill["items"].as<JsonArray>()) {
    if (n >= 150) break;
    String name = clean(it["n"] | "Item");
    double p = it["p"] | 0.0, q = it["q"] | 1.0;
    if (q <= 0) continue;
    double amt = r2(p * q);
    sub += amt; totQty += q; n++;
    for (auto& ln : wrapText(name, W)) o.line(ln);
    o.line(lr(qtyStr(q) + " x " + money(p), money(amt), W));
  }
  sub = r2(sub);
  o.line(sepD);
  o.line("Items: " + String(n) + "   Qty: " + qtyStr(totQty));

  // ---------- TOTALS ----------
  double disc = r2(min(max((double)(bill["discount"] | 0.0), 0.0), sub));
  double taxP = max((double)(bill["taxPercent"] | 0.0), 0.0);
  double tax  = r2((sub - disc) * taxP / 100.0);
  double total = r2(sub - disc + tax);

  o.line(lr("Subtotal", money(sub), W));
  if (disc > 0) o.line(lr("Discount", "-" + money(disc), W));
  if (taxP > 0) o.line(lr(clean(csd("taxName", "Tax").c_str()) + " @" + qtyStr(taxP) + "%", money(tax), W));
  o.line(sepE);
  o.line(lr("TOTAL", cur + money(total), W / 2), true, true);
  o.line(sepE);

  String pay = clean(bill["payMode"] | "");
  if (pay.length()) o.line("Paid by: " + pay);

  // ---------- FOOTER ----------
  String ft = cs("footer");
  if (ft.length()) { o.line(""); centerBlock(o, clean(ft.c_str()), W, false, false); }
  o.feed(ci("feed", 4));
}

String currentBillNo() { return cs("prefix") + String(ci("nextBill", 1)); }

// =====================================================================
//  HTTP HANDLERS
// =====================================================================
void sendJsonCode(JsonDocument& d, int code) {
  String out; serializeJson(d, out);
  server.send(code, "application/json", out);
}
void sendJson(JsonDocument& d) { sendJsonCode(d, 200); }
void sendOk() { server.send(200, "application/json", "{\"ok\":true}"); }
bool readBody(JsonDocument& d) {
  return deserializeJson(d, server.arg("plain")) == DeserializationError::Ok;
}

void handleData() {
  JsonDocument d;
  d["company"]  = companyDoc;
  d["products"] = productsDoc;
  sendJson(d);
}

void handleSaveCompany() {
  JsonDocument in;
  if (!readBody(in)) { server.send(400, "text/plain", "Bad JSON"); return; }
  const char* strKeys[] = {"name", "address", "phone", "email", "taxId", "footer", "currency", "taxName", "prefix"};
  for (const char* k : strKeys) if (!in[k].isNull()) companyDoc[k] = in[k].as<String>();

  companyDoc["taxPercent"] = max(0.0, in["taxPercent"].as<double>());
  companyDoc["nextBill"]   = max(1L, in["nextBill"].as<long>());
  companyDoc["feed"]       = constrain(in["feed"].as<int>(), 0, 20);
  companyDoc["width"]      = constrain(in["width"].as<int>(), 16, 64);
  long baud = in["baud"].as<long>();
  companyDoc["baud"]       = (baud >= 1200) ? baud : 9600;

  saveJson("/company.json", companyDoc);
  startPrinter();
  sendOk();
}

void handleSaveProducts() {
  JsonDocument in;
  if (!readBody(in) || !in.is<JsonArray>()) { server.send(400, "text/plain", "Bad JSON"); return; }
  JsonDocument nd;
  JsonArray na = nd.to<JsonArray>();
  for (JsonObject p : in.as<JsonArray>()) {
    String name = p["name"].as<String>();
    name.trim();
    if (name.length() == 0) continue;
    JsonObject o = na.add<JsonObject>();
    o["id"]    = p["id"].as<String>();
    o["name"]  = name;
    o["price"] = max(0.0, p["price"].as<double>());
  }
  productsDoc = nd;
  if (!saveJson("/products.json", productsDoc)) { server.send(500, "text/plain", "Flash write failed"); return; }
  sendOk();
}

void handlePreview() {
  JsonDocument bill;
  if (!readBody(bill)) { server.send(400, "text/plain", "Bad JSON"); return; }
  JsonDocument resp;
  PreviewOut po;
  po.arr = resp["lines"].to<JsonArray>();
  renderBill(bill, po, currentBillNo());
  resp["width"] = constrain(ci("width", 32), 16, 64);
  sendJson(resp);
}

void handlePrint() {
  JsonDocument bill;
  if (!readBody(bill)) { server.send(400, "text/plain", "Bad JSON"); return; }
  if (bill["items"].as<JsonArray>().size() == 0) { server.send(400, "text/plain", "No items"); return; }

  String no = currentBillNo();
  PrinterOut po;
  po.begin();
  renderBill(bill, po, no);

  companyDoc["nextBill"] = ci("nextBill", 1) + 1;
  saveJson("/company.json", companyDoc);

  JsonDocument resp;
  resp["ok"] = true; resp["bill"] = no; resp["next"] = ci("nextBill", 1);
  sendJson(resp);
}

void handleTest() {
  JsonDocument bill;
  deserializeJson(bill,
    "{\"items\":[{\"n\":\"Sample item one\",\"p\":50,\"q\":2},"
    "{\"n\":\"A very long sample product name to test wrapping\",\"p\":12.5,\"q\":1.5}],"
    "\"discount\":5,\"taxPercent\":5,\"customer\":\"Test\",\"payMode\":\"Cash\",\"dt\":\"01/01/2026 10:00\"}");
  PrinterOut po;
  po.begin();
  renderBill(bill, po, "TEST");
  sendOk();
}

void handleRoot() { server.send_P(200, "text/html", INDEX_HTML); }

void handleNotFound() {                       // captive portal redirect
  server.sendHeader("Location", "http://" + WiFi.softAPIP().toString() + "/", true);
  server.send(302, "text/plain", "");
}

// =====================================================================
//  SETUP / LOOP
// =====================================================================
void setup() {
  Serial.begin(115200);
  if (!LittleFS.begin(true)) Serial.println("LittleFS mount failed");

  loadJson("/company.json", companyDoc);
  ensureCompanyDefaults();
  saveJson("/company.json", companyDoc);

  if (!loadJson("/products.json", productsDoc) || !productsDoc.is<JsonArray>()) {
    JsonDocument d;
    JsonArray a = d.to<JsonArray>();
    const char* names[] = {"Tea", "Coffee", "Biscuit", "Water Bottle"};
    double prices[]     = {10, 15, 20, 20};
    for (int i = 0; i < 4; i++) {
      JsonObject o = a.add<JsonObject>();
      o["id"] = String("s") + i; o["name"] = names[i]; o["price"] = prices[i];
    }
    productsDoc = d;
    saveJson("/products.json", productsDoc);
  }

  startPrinter();

  WiFi.mode(WIFI_AP);
  WiFi.softAP(AP_SSID, AP_PASS);
  dns.start(53, "*", WiFi.softAPIP());
  Serial.print("AP started. Open http://"); Serial.println(WiFi.softAPIP());

  server.on("/", HTTP_GET, handleRoot);
  server.on("/api/data",     HTTP_GET,  handleData);
  server.on("/api/company",  HTTP_POST, handleSaveCompany);
  server.on("/api/products", HTTP_POST, handleSaveProducts);
  server.on("/api/preview",  HTTP_POST, handlePreview);
  server.on("/api/print",    HTTP_POST, handlePrint);
  server.on("/api/test",     HTTP_POST, handleTest);
  server.onNotFound(handleNotFound);
  server.begin();
}

void loop() {
  dns.processNextRequest();
  server.handleClient();
}