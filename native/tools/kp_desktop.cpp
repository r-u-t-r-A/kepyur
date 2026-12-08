// kp_desktop: kepyur's web UI as a desktop app. The radio runs natively (as kp_live: libusb, no WebUSB, no
// browser in the USB path); the page (web/app, built into build/web/site) is served on 127.0.0.1 and talks to it
// over one WebSocket, in place of the web version's worker (web/kepyur_web.cpp). The page is shown in a Chrome/
// Chromium/Edge app window (--app: no tabs, no address bar) with a profile of its own; closing the window ends it.
//
//   kp_desktop [--port 47800] [--site DIR] [--browser PATH] [--no-browser] [--console] [--debug] [-v]
//   (--debug: the page's ?debug overlay: stream tests, the live numbers, the log and Copy report)
//
// Linux and Windows (MinGW-w64; the adapter on the WinUSB driver, set up by Kepyur-driver.exe: tools/kp_driver.cpp,
// the "driver status|install|repair|undo" command; each adapter in the "usb" event then also has its "driver",
// windrv_logic.h's state). Windows: Edge or Chrome for the
// window, the page from site\ beside the .exe, and the console hidden once the window is up when started by a
// double click (--console keeps it).
//
// The socket (/ws), page -> host, text: "cmd LINE" (web/kepyur_web.cpp's commands, each answered by a "reply"
// event), "ack MS" (the last frame was drawn, MS after it was sent: Radio::note_display; the next may come).
// Host -> page, text: the web version's events as JSON ({"ev":"reply"|"status"|"osd",...}) plus {"ev":"log","text"}
// (the radio's log lines) and {"ev":"usb","devices":[{vendorId,productId,id}]} (the adapters plugged in, sent on
// connect and on every change: the page's navigator.usb stand-in, web/app/src/lib/nativeusb.js).
// Host -> page, binary: a frame, u32 width, u32 height, f64 Date.now() ms (little-endian), then width*height RGBA.
// One frame in flight; the rest are skipped until its ack (as in the web version).
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
#endif
#include <libusb.h>
#include <signal.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "log.h"
#include "radio.h"
#include "receiver.h"
#include "session.h"
#include "spectrum.h"
#include "usbmode.h"
#include "windrv_logic.h"
#ifdef _WIN32
#include <shellapi.h>

#include "windrv.h"
#endif

namespace {
namespace fs = std::filesystem;

#ifdef _WIN32
using sock_t = SOCKET;
const sock_t kBadSock = INVALID_SOCKET;
constexpr int kNoSignal = 0;
void close_sock(sock_t s) { closesocket(s); }
void shut_sock(sock_t s) { shutdown(s, SD_BOTH); }
#else
using sock_t = int;
const sock_t kBadSock = -1;
constexpr int kNoSignal = MSG_NOSIGNAL;
void close_sock(sock_t s) { ::close(s); }
void shut_sock(sock_t s) { ::shutdown(s, SHUT_RDWR); }
#endif

std::atomic<bool> g_stop{false};

double now_ms() {
  return std::chrono::duration<double, std::milli>(std::chrono::system_clock::now().time_since_epoch()).count();
}

std::string jstr(const std::string &s) {
  std::string o = "\"";
  for (char c : s) {
    if (c == '"' || c == '\\') o += '\\';
    if (static_cast<unsigned char>(c) < 0x20) continue;
    o += c;
  }
  return o + "\"";
}

// ---- the WebSocket handshake's SHA-1 + base64 (RFC 6455 4.2.2) ----
std::string sha1(const std::string &msg) {
  uint32_t h[5] = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0};
  std::string m = msg;
  const uint64_t bits = static_cast<uint64_t>(msg.size()) * 8;
  m += static_cast<char>(0x80);
  while (m.size() % 64 != 56) m += '\0';
  for (int i = 7; i >= 0; i--) m += static_cast<char>(bits >> (i * 8));
  const auto rol = [](uint32_t x, int n) { return (x << n) | (x >> (32 - n)); };
  for (size_t off = 0; off < m.size(); off += 64) {
    uint32_t w[80];
    for (int i = 0; i < 16; i++)
      w[i] = static_cast<uint32_t>(static_cast<uint8_t>(m[off + 4 * i])) << 24 |
             static_cast<uint32_t>(static_cast<uint8_t>(m[off + 4 * i + 1])) << 16 |
             static_cast<uint32_t>(static_cast<uint8_t>(m[off + 4 * i + 2])) << 8 |
             static_cast<uint32_t>(static_cast<uint8_t>(m[off + 4 * i + 3]));
    for (int i = 16; i < 80; i++) w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
    for (int i = 0; i < 80; i++) {
      uint32_t f, k;
      if (i < 20) f = (b & c) | (~b & d), k = 0x5A827999;
      else if (i < 40) f = b ^ c ^ d, k = 0x6ED9EBA1;
      else if (i < 60) f = (b & c) | (b & d) | (c & d), k = 0x8F1BBCDC;
      else f = b ^ c ^ d, k = 0xCA62C1D6;
      const uint32_t t = rol(a, 5) + f + e + k + w[i];
      e = d, d = c, c = rol(b, 30), b = a, a = t;
    }
    h[0] += a, h[1] += b, h[2] += c, h[3] += d, h[4] += e;
  }
  std::string out;
  for (uint32_t x : h)
    for (int i = 3; i >= 0; i--) out += static_cast<char>(x >> (i * 8));
  return out;
}

std::string base64(const std::string &in) {
  static const char *t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string o;
  size_t i = 0;
  for (; i + 2 < in.size(); i += 3) {
    const uint32_t v = static_cast<uint8_t>(in[i]) << 16 | static_cast<uint8_t>(in[i + 1]) << 8 | static_cast<uint8_t>(in[i + 2]);
    o += t[v >> 18], o += t[(v >> 12) & 63], o += t[(v >> 6) & 63], o += t[v & 63];
  }
  if (i + 1 == in.size()) {
    const uint32_t v = static_cast<uint8_t>(in[i]) << 16;
    o += t[v >> 18], o += t[(v >> 12) & 63], o += "==";
  } else if (i + 2 == in.size()) {
    const uint32_t v = static_cast<uint8_t>(in[i]) << 16 | static_cast<uint8_t>(in[i + 1]) << 8;
    o += t[v >> 18], o += t[(v >> 12) & 63], o += t[(v >> 6) & 63], o += '=';
  }
  return o;
}

bool send_all(sock_t fd, const void *p, size_t n) {
  const auto *b = static_cast<const char *>(p);
  while (n) {
    const auto k = ::send(fd, b, static_cast<int>(std::min<size_t>(n, 1 << 20)), kNoSignal);
    if (k <= 0) return false;
    b += k, n -= static_cast<size_t>(k);
  }
  return true;
}

bool recv_all(sock_t fd, void *p, size_t n) {
  auto *b = static_cast<char *>(p);
  while (n) {
    const auto k = ::recv(fd, b, static_cast<int>(std::min<size_t>(n, 1 << 20)), 0);
    if (k <= 0) return false;
    b += k, n -= static_cast<size_t>(k);
  }
  return true;
}

// The page's socket. Writes from several threads (events, frames) under one lock.
struct Client {
  sock_t fd;
  std::mutex wm;
  std::atomic<bool> alive{true};
  explicit Client(sock_t f) : fd(f) {}
  ~Client() { close_sock(fd); }
  bool send_frame(int opcode, const void *data, size_t n, const void *prefix = nullptr, size_t pn = 0) {
    if (!alive) return false;
    const size_t len = n + pn;
    uint8_t hdr[10];
    size_t hn = 2;
    hdr[0] = static_cast<uint8_t>(0x80 | opcode);
    if (len < 126) {
      hdr[1] = static_cast<uint8_t>(len);
    } else if (len < 65536) {
      hdr[1] = 126, hdr[2] = static_cast<uint8_t>(len >> 8), hdr[3] = static_cast<uint8_t>(len);
      hn = 4;
    } else {
      hdr[1] = 127;
      for (int i = 0; i < 8; i++) hdr[2 + i] = static_cast<uint8_t>(static_cast<uint64_t>(len) >> (56 - 8 * i));
      hn = 10;
    }
    std::lock_guard<std::mutex> l(wm);
    const bool ok = send_all(fd, hdr, hn) && (!pn || send_all(fd, prefix, pn)) && send_all(fd, data, n);
    if (!ok) {
      alive = false;
      shut_sock(fd);
    }
    return ok;
  }
  bool text(const std::string &s) { return send_frame(1, s.data(), s.size()); }
};

std::mutex g_cm;
std::shared_ptr<Client> g_client;  // the page connected now (a newer one replaces it)
std::atomic<int> g_clients{0};     // sockets open now
std::atomic<double> g_last_client_ms{0};

std::shared_ptr<Client> client() {
  std::lock_guard<std::mutex> l(g_cm);
  return g_client && g_client->alive ? g_client : nullptr;
}

void to_page(const std::string &json) {
  if (auto c = client()) c->text(json);
}

// ---- the radio and its commands (as web/kepyur_web.cpp) ----
std::unique_ptr<kp::Radio> g_radio;
std::mutex g_qm;
std::condition_variable g_qcv;
std::deque<std::string> g_cmds;

void reply(const std::string &cmd, bool ok, const std::string &text) {
  to_page("{\"ev\":\"reply\",\"cmd\":" + jstr(cmd) + ",\"ok\":" + (ok ? "true" : "false") + ",\"text\":" + jstr(text) +
          "}");
}

// frames: the decoder thread copies into the slot, the sender thread sends it; one in flight until the page's ack
std::mutex g_fm;
std::condition_variable g_fcv;
std::vector<uint8_t> g_frame;
uint32_t g_fw = 0, g_fh = 0;
double g_fts = 0;
bool g_fready = false;
std::atomic<bool> g_frame_busy{false};
std::atomic<uint64_t> g_sent{0}, g_skipped{0};

void on_frame(const kp::Frame &f) {
  if (!f.finished()) return;  // (strips are off: every frame is a whole picture)
  if (!client() || g_frame_busy.exchange(true)) {
    g_skipped++;
    return;
  }
  {
    std::lock_guard<std::mutex> l(g_fm);
    const size_t px = static_cast<size_t>(f.width) * f.height;
    g_frame.resize(px * 4);
    auto *d = reinterpret_cast<uint32_t *>(g_frame.data());
    const auto *s = reinterpret_cast<const uint32_t *>(f.data);
    for (size_t i = 0; i < px; i++) d[i] = s[i] | 0xff000000u;  // RGBX -> opaque RGBA
    g_fw = static_cast<uint32_t>(f.width), g_fh = static_cast<uint32_t>(f.height), g_fts = now_ms();
    g_fready = true;
  }
  g_fcv.notify_one();
}

void frame_sender() {
  std::vector<uint8_t> buf;
  while (!g_stop) {
    uint8_t hdr[16];
    {
      std::unique_lock<std::mutex> l(g_fm);
      g_fcv.wait_for(l, std::chrono::milliseconds(200), [] { return g_fready || g_stop.load(); });
      if (!g_fready) continue;
      g_fready = false;
      buf.swap(g_frame);
      std::memcpy(hdr, &g_fw, 4), std::memcpy(hdr + 4, &g_fh, 4), std::memcpy(hdr + 8, &g_fts, 8);
    }
    auto c = client();
    if (!c || !c->send_frame(2, buf.data(), buf.size(), hdr, sizeof hdr)) {
      g_frame_busy = false;  // nobody to ack it
      continue;
    }
    g_sent++;
  }
}

std::string port_path(libusb_device *d) {
  uint8_t ports[8];
  const int n = libusb_get_port_numbers(d, ports, 8);
  std::string s;
  for (int i = 0; i < n; i++) s += (i ? "." : "") + std::to_string(ports[i]);
  return s;
}

// kepyur's adapters (tools/windrv_logic.h, as web/app/src/lib/app.svelte.js ADAPTERS)
bool ours(uint16_t vid, uint16_t pid) { return kp::windrv::ours(vid, pid); }

std::string usb3() {
  libusb_context *ctx = nullptr;
  if (libusb_init(&ctx) != 0) return "Failed: libusb_init";
  libusb_device **list = nullptr;
  const ssize_t n = libusb_get_device_list(ctx, &list);
  int bus = -1, speed = 0;
  std::string port;
  for (ssize_t i = 0; i < n; i++) {
    libusb_device_descriptor dd{};
    if (libusb_get_device_descriptor(list[i], &dd) == 0 && wsdr::realtek_pid(dd.idVendor, dd.idProduct) == wsdr::kPid8812bu) {
      bus = libusb_get_bus_number(list[i]);
      port = port_path(list[i]);
      speed = libusb_get_device_speed(list[i]);
      break;
    }
  }
  if (list) libusb_free_device_list(list, 1);
  libusb_exit(ctx);
  if (bus < 0) return "NotFound";
  if (speed >= LIBUSB_SPEED_SUPER) return "NotNeeded";
  std::string detail;
  const auto r = wsdr::request_usb3(wsdr::kPid8812bu, bus, port, &detail);
  return std::string(wsdr::usb3_switch_name(r)) + (detail.empty() ? "" : ": " + detail);
}

std::string channels_json() {
  std::string o = "[";
  for (const auto &c : kp::fpv_channels())
    o += std::string(o.size() > 1 ? "," : "") + "{\"name\":\"" + c.name + "\",\"mhz\":" + std::to_string(static_cast<int>(c.mhz)) + "}";
  return o + "]";
}

// ---- the adapter's driver (Windows: WinUSB, set up by Kepyur-driver.exe, tools/kp_driver.cpp) ----
// "driver status|install|repair|undo", answered with Kepyur-driver's JSON result ({"ok","msg","adapters","lock",...})
#ifdef _WIN32
std::string driver_json(bool ok, const std::string &msg) {
  const auto lock = kp::windrv::read_lock();
  return "{\"ok\":" + std::string(ok ? "true" : "false") + ",\"msg\":" + jstr(msg) + "," +
         kp::windrv::json_body(kp::windrv::adapters(lock), lock) + "}";
}

// Kepyur-driver.exe from beside this .exe, with administrator rights (Windows asks the user), waited for
std::string run_driver_helper(const std::string &op, bool &ok) {
  ok = false;
  wchar_t b[32768];
  const DWORD n = GetModuleFileNameW(nullptr, b, 32768);
  const fs::path helper = fs::path(std::wstring(b, n)).parent_path() / "Kepyur-driver.exe";
  std::error_code ec;
  if (!fs::exists(helper, ec)) return driver_json(false, "Kepyur-driver.exe is missing: keep the Kepyur folder together.");
  wchar_t tmp[MAX_PATH + 1];
  const DWORD tn = GetTempPathW(MAX_PATH + 1, tmp);
  const fs::path out = fs::path(std::wstring(tmp, tn)) / ("kepyur-driver-" + std::to_string(GetCurrentProcessId()) + ".json");
  fs::remove(out, ec);
  wchar_t la[MAX_PATH];
  const DWORD ln = GetEnvironmentVariableW(L"LOCALAPPDATA", la, MAX_PATH);
  const fs::path logdir = (ln && ln < MAX_PATH ? fs::path(std::wstring(la, ln)) : fs::path(std::wstring(tmp, tn))) / "Kepyur";
  fs::create_directories(logdir, ec);
  const std::wstring params = kp::windrv::widen(op) + L" --out \"" + out.wstring() + L"\" --log \"" +
                              (logdir / "driver.log").wstring() + L"\"";
  SHELLEXECUTEINFOW sei{};
  sei.cbSize = sizeof sei;
  sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
  sei.hwnd = GetForegroundWindow();  // the prompt in front of Kepyur's window, not behind it
  sei.lpVerb = L"runas";
  const std::wstring file = helper.wstring();
  sei.lpFile = file.c_str();
  sei.lpParameters = params.c_str();
  sei.nShow = SW_HIDE;
  KP_LOGI("driver: starting Kepyur-driver %s", op.c_str());
  if (!ShellExecuteExW(&sei) || !sei.hProcess) {
    const DWORD e = GetLastError();
    if (e == ERROR_CANCELLED) return driver_json(false, "Windows' permission prompt was declined: nothing was changed.");
    return driver_json(false, "Kepyur-driver.exe did not start (error " + std::to_string(e) + ").");
  }
  if (WaitForSingleObject(sei.hProcess, 300000) == WAIT_TIMEOUT) {
    CloseHandle(sei.hProcess);
    return driver_json(false, "Kepyur-driver.exe is taking longer than 5 minutes; see its log in " + logdir.string() + ".");
  }
  DWORD code = 1;
  GetExitCodeProcess(sei.hProcess, &code);
  CloseHandle(sei.hProcess);
  std::ifstream f(out, std::ios::binary);
  std::ostringstream body;
  body << f.rdbuf();
  f.close();
  fs::remove(out, ec);
  if (body.str().empty())
    return driver_json(false, "Kepyur-driver.exe ended without a result (exit code " + std::to_string(code) + ").");
  ok = code == 0;
  return body.str();
}
#endif

void driver_cmd(const std::string &sub) {
#ifdef _WIN32
  if (sub == "status") return reply("driver", true, driver_json(true, "status"));
  if (sub != "install" && sub != "repair" && sub != "undo") return reply("driver", false, driver_json(false, "bad arguments"));
  g_radio->close();  // the adapter restarts under its new driver: nothing may hold it
  bool ok = false;
  const std::string r = run_driver_helper(sub, ok);
  reply("driver", ok, r);
#else
  (void)sub;
  reply("driver", false, "{\"ok\":false,\"msg\":\"Only Windows needs a driver set up.\"}");
#endif
}

kp::Kind kind_of(int k) { return k == 1 ? kp::Kind::Hdz : kp::Kind::Analog; }

void run(const std::string &line) {
  std::istringstream in(line);
  std::string op;
  in >> op;
  auto args = [&](auto &...v) {
    if ((in >> ... >> v)) return true;
    reply(op, false, "bad arguments");
    return false;
  };
  try {
    if (op == "usb3") {
      reply(op, true, usb3());
    } else if (op == "open") {
      g_radio->open(-1);
      reply(op, true, g_radio->superspeed() ? "USB 3" : "USB 2");
    } else if (op == "close") {
      g_radio->close();
      reply(op, true, "closed");
    } else if (op == "idle") {
      g_radio->idle();
      reply(op, true, "idle");
    } else if (op == "scan") {
      int systems = 0, kind = 0;
      double hz = 0;
      if (!args(systems, hz, kind)) return;
      g_radio->scan(systems, hz, kind_of(kind));
      reply(op, true, "scanning");
    } else if (op == "stop") {
      g_radio->stop_scan();
      reply(op, true, "stopped");
    } else if (op == "watch") {
      double hz = 0;
      int kind = 0;
      if (!args(hz, kind)) return;
      g_radio->watch(hz, kind_of(kind));
      reply(op, true, "watching");
    } else if (op == "channels") {
      reply(op, true, channels_json());
    } else if (op == "diversity") {
      int d = 0;
      if (!args(d)) return;
      g_radio->set_diversity(d == 2 ? kp::Diversity::Best : d == 1 ? kp::Diversity::Combine : kp::Diversity::One);
      reply(op, true, std::to_string(d));
    } else if (op == "comb") {
      int on = 0;
      if (!args(on)) return;
      g_radio->set_comb(on != 0);
      reply(op, true, on ? "on" : "off");
    } else if (op == "watchrate") {
      int r = 1;
      if (!args(r)) return;
      g_radio->set_watch_rate(r);
      reply(op, true, std::to_string(r));
    } else if (op == "driver") {
      std::string sub;
      if (!args(sub)) return;
      driver_cmd(sub);
    } else if (op == "test") {
      int r = 2;
      double secs = 20;
      if (!args(r, secs)) return;
      g_radio->stream_test(r, secs);
      reply(op, true, "stream test started");
    } else {
      reply(op, false, "unknown command");
    }
  } catch (const std::exception &e) {
    reply(op, false, e.what());
  }
}

void command_loop() {
  while (!g_stop) {
    std::unique_lock<std::mutex> l(g_qm);
    g_qcv.wait_for(l, std::chrono::milliseconds(200), [] { return !g_cmds.empty() || g_stop.load(); });
    if (g_cmds.empty()) continue;
    const std::string c = std::move(g_cmds.front());
    g_cmds.pop_front();
    l.unlock();
    run(c);
  }
}

void status_loop() {
  while (!g_stop) {
    std::this_thread::sleep_for(std::chrono::milliseconds(250));
    if (!client()) continue;
    char t[32];
    std::snprintf(t, sizeof t, "%.0f", now_ms());
    to_page(std::string("{\"ev\":\"status\",\"t\":") + t + ",\"sent\":" + std::to_string(g_sent.load()) + ",\"skipped\":" +
            std::to_string(g_skipped.load()) + ",\"st\":" + g_radio->status_json() + "}");
  }
}

void osd_loop() {
  uint32_t last = 0;
  while (!g_stop) {
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    hdz::Osd o;
    const uint32_t gen = g_radio->osd(o);
    if (gen == last) continue;
    last = gen;
    std::string j = "{\"ev\":\"osd\",\"gen\":" + std::to_string(gen) + ",\"cols\":" + std::to_string(o.cols) +
                    ",\"rows\":" + std::to_string(o.rows) + ",\"cells\":[";
    for (int r = 0; r < o.rows; r++)
      for (int c = 0; c < o.cols; c++) j += (r || c ? "," : "") + std::to_string(o.cell[r][c]);
    to_page(j + "]}");
  }
}

// The adapters plugged in, for the page's navigator.usb stand-in: sent when it changes and to each new page.
std::mutex g_um;
std::string g_usb_json;
void usb_loop() {
  libusb_context *ctx = nullptr;
  if (libusb_init(&ctx) != 0) return;
  while (!g_stop) {
    libusb_device **list = nullptr;
    const ssize_t n = libusb_get_device_list(ctx, &list);
    std::string j = "{\"ev\":\"usb\",\"devices\":[";
    bool first = true;
#ifdef _WIN32
    // each adapter's driver as Windows has it (libusb lists it whatever the driver, but opens it only on WinUSB);
    // matched by port, else by USB ID
    const auto win = kp::windrv::adapters(kp::windrv::read_lock());
    std::vector<bool> used(win.size());
    auto driver_of = [&](uint16_t vid, uint16_t pid, const std::string &port) -> std::string {
      for (int pass = 0; pass < 2; pass++)
        for (size_t k = 0; k < win.size(); k++)
          if (!used[k] && win[k].vid == vid && win[k].pid == pid && (pass == 1 || (!port.empty() && win[k].port == port))) {
            used[k] = true;
            return std::string(",\"driver\":\"") + kp::windrv::state_name(win[k].state) + "\",\"package\":" +
                   (win[k].package ? "true" : "false") + ",\"instance\":" + jstr(win[k].instance);
          }
      return "";
    };
#else
    auto driver_of = [](uint16_t, uint16_t, const std::string &) { return std::string(); };
#endif
    for (ssize_t i = 0; i < n; i++) {
      libusb_device_descriptor dd{};
      if (libusb_get_device_descriptor(list[i], &dd) != 0 || !ours(dd.idVendor, dd.idProduct)) continue;
      j += std::string(first ? "" : ",") + "{\"vendorId\":" + std::to_string(dd.idVendor) + ",\"productId\":" +
           std::to_string(dd.idProduct) + ",\"id\":\"" + std::to_string(libusb_get_bus_number(list[i])) + "-" +
           std::to_string(libusb_get_device_address(list[i])) + "\"" + driver_of(dd.idVendor, dd.idProduct, port_path(list[i])) + "}";
      first = false;
    }
    if (list) libusb_free_device_list(list, 1);
#ifdef _WIN32
    // an adapter libusb does not list (no driver at all, or one with a problem) is still one to set up
    for (size_t k = 0; k < win.size(); k++) {
      if (used[k]) continue;
      j += std::string(first ? "" : ",") + "{\"vendorId\":" + std::to_string(win[k].vid) + ",\"productId\":" +
           std::to_string(win[k].pid) + ",\"id\":" + jstr("w:" + win[k].instance) + ",\"driver\":\"" +
           kp::windrv::state_name(win[k].state) + "\",\"package\":" + (win[k].package ? "true" : "false") +
           ",\"instance\":" + jstr(win[k].instance) + "}";
      first = false;
    }
#endif
    // kp_desktop_sim: the simulated receiver (tools/sim_receiver.cpp) is an adapter that is always plugged in
    if (std::getenv("KP_SIM_FILE")) j += std::string(first ? "" : ",") + "{\"vendorId\":9047,\"productId\":312,\"id\":\"sim\"}";
    j += "]}";
    bool changed;
    {
      std::lock_guard<std::mutex> l(g_um);
      changed = j != g_usb_json;
      g_usb_json = j;
    }
    if (changed) to_page(j);
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
  }
  libusb_exit(ctx);
}

void log_sink(kp::LogLevel l, const char *line) {
  static const char *tag[] = {"D", "I", "W", "E"};
  to_page(std::string("{\"ev\":\"log\",\"text\":") + jstr(std::string("[kepyur ") + tag[static_cast<int>(l)] + "] " + line) + "}");
}

// ---- HTTP: the built site, and the socket ----
fs::path g_site;
int g_port = 47800;

const char *mime(const std::string &p) {
  const auto ext = p.substr(p.find_last_of('.') + 1);
  if (ext == "html") return "text/html; charset=utf-8";
  if (ext == "js" || ext == "mjs") return "text/javascript";
  if (ext == "css") return "text/css";
  if (ext == "svg") return "image/svg+xml";
  if (ext == "png") return "image/png";
  if (ext == "json") return "application/json";
  if (ext == "webmanifest") return "application/manifest+json";
  if (ext == "ttf") return "font/ttf";
  if (ext == "woff2") return "font/woff2";
  if (ext == "wasm") return "application/wasm";
  return "application/octet-stream";
}

void http_reply(sock_t fd, const char *status, const char *type, const std::string &body) {
  std::string h = std::string("HTTP/1.1 ") + status + "\r\nContent-Type: " + type + "\r\nContent-Length: " +
                  std::to_string(body.size()) + "\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n";
  send_all(fd, h.data(), h.size()) && send_all(fd, body.data(), body.size());
}

void serve_socket(sock_t fd) {
  auto c = std::make_shared<Client>(fd);
  {
    std::lock_guard<std::mutex> l(g_cm);
    if (g_client) {  // one page at a time: a reload (or a second window) takes over
      g_client->alive = false;
      shut_sock(g_client->fd);
    }
    g_client = c;
  }
  g_clients++;
  g_frame_busy = false;
  {
    std::lock_guard<std::mutex> l(g_um);
    if (!g_usb_json.empty()) c->text(g_usb_json);
  }
  std::string msg;
  while (c->alive && !g_stop) {
    uint8_t h[2];
    if (!recv_all(fd, h, 2)) break;
    const int op = h[0] & 0x0f;
    const bool fin = h[0] & 0x80;
    uint64_t len = h[1] & 0x7f;
    if (len == 126) {
      uint8_t e[2];
      if (!recv_all(fd, e, 2)) break;
      len = static_cast<uint64_t>(e[0]) << 8 | e[1];
    } else if (len == 127) {
      uint8_t e[8];
      if (!recv_all(fd, e, 8)) break;
      len = 0;
      for (uint8_t b : e) len = len << 8 | b;
    }
    if (len > (1u << 20)) break;  // the page only sends short lines
    uint8_t mask[4] = {0, 0, 0, 0};
    if ((h[1] & 0x80) && !recv_all(fd, mask, 4)) break;
    std::string p(len, '\0');
    if (len && !recv_all(fd, p.data(), len)) break;
    for (size_t i = 0; i < p.size(); i++) p[i] = static_cast<char>(p[i] ^ mask[i & 3]);
    if (op == 8) break;                                        // close
    if (op == 9) { c->send_frame(10, p.data(), p.size()); continue; }  // ping -> pong
    if (op == 10) continue;
    msg += p;
    if (!fin) continue;
    if (msg.rfind("cmd ", 0) == 0) {
      {
        std::lock_guard<std::mutex> l(g_qm);
        g_cmds.push_back(msg.substr(4));
      }
      g_qcv.notify_one();
    } else if (msg.rfind("ack ", 0) == 0) {
      const double ms = std::atof(msg.c_str() + 4);
      if (g_radio && ms > 0) g_radio->note_display(ms);
      g_frame_busy = false;
    }
    msg.clear();
  }
  c->alive = false;
  {
    std::lock_guard<std::mutex> l(g_cm);
    if (g_client == c) g_client.reset();
  }
  g_frame_busy = false;
  g_clients--;
  g_last_client_ms = now_ms();
}

void serve(sock_t fd) {
  std::string req;
  char buf[4096];
  while (req.find("\r\n\r\n") == std::string::npos && req.size() < 65536) {
    const auto k = ::recv(fd, buf, sizeof buf, 0);
    if (k <= 0) return (void)close_sock(fd);
    req.append(buf, static_cast<size_t>(k));
  }
  std::istringstream in(req);
  std::string method, target, line;
  in >> method >> target;
  std::getline(in, line);
  std::string key, origin, upgrade;
  while (std::getline(in, line) && line != "\r") {
    const auto colon = line.find(':');
    if (colon == std::string::npos) continue;
    std::string k = line.substr(0, colon), v = line.substr(colon + 1);
    for (auto &ch : k) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    while (!v.empty() && (v.front() == ' ')) v.erase(0, 1);
    while (!v.empty() && (v.back() == '\r' || v.back() == ' ')) v.pop_back();
    if (k == "sec-websocket-key") key = v;
    else if (k == "origin") origin = v;
    else if (k == "upgrade") upgrade = v;
  }
  std::string path = target.substr(0, target.find('?'));
  if (path == "/ws") {
    // only this app's own page: any web site could open a socket to 127.0.0.1 otherwise
    const std::string p = std::to_string(g_port);
    if (key.empty() || (origin != "http://127.0.0.1:" + p && origin != "http://localhost:" + p)) {
      http_reply(fd, "403 Forbidden", "text/plain", "forbidden\n");
      return (void)close_sock(fd);
    }
    const std::string accept = base64(sha1(key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"));
    const std::string h = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                          "Sec-WebSocket-Accept: " + accept + "\r\n\r\n";
    if (!send_all(fd, h.data(), h.size())) return (void)close_sock(fd);
    const int one = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char *>(&one), sizeof one);
    // a page that stops reading for 2 s is gone
#ifdef _WIN32
    const DWORD tv = 2000;
#else
    const timeval tv{2, 0};
#endif
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char *>(&tv), sizeof tv);
    return serve_socket(fd);  // (Client closes fd)
  }
  if (method != "GET" || path.find("..") != std::string::npos) {
    http_reply(fd, "400 Bad Request", "text/plain", "bad request\n");
    return (void)close_sock(fd);
  }
  if (path.empty() || path.back() == '/') path += "index.html";
  std::ifstream f(g_site / path.substr(1), std::ios::binary);
  if (!f) {
    http_reply(fd, "404 Not Found", "text/plain", "not found\n");
    return (void)close_sock(fd);
  }
  std::ostringstream body;
  body << f.rdbuf();
  http_reply(fd, "200 OK", mime(path), body.str());
  close_sock(fd);
}

// ---- the window ----
// A Chrome/Chromium/Edge app window on its own profile (so it is a browser process of its own, which lives as long
// as the window): Linux under $XDG_DATA_HOME/kepyur-desktop, Windows under %LOCALAPPDATA%\kepyur-desktop.
#ifdef _WIN32
fs::path env_path(const wchar_t *name) {
  wchar_t b[MAX_PATH];
  const DWORD n = GetEnvironmentVariableW(name, b, MAX_PATH);
  return n && n < MAX_PATH ? fs::path(b) : fs::path();
}

std::string find_browser(const std::string &given) {
  if (!given.empty()) return given;
  const fs::path pf = env_path(L"ProgramFiles"), pf86 = env_path(L"ProgramFiles(x86)"), local = env_path(L"LOCALAPPDATA");
  for (const fs::path &p : {pf / "Google/Chrome/Application/chrome.exe", pf86 / "Google/Chrome/Application/chrome.exe",
                            local / "Google/Chrome/Application/chrome.exe", pf86 / "Microsoft/Edge/Application/msedge.exe",
                            pf / "Microsoft/Edge/Application/msedge.exe"}) {
    std::error_code ec;
    if (!p.empty() && fs::exists(p, ec)) return p.string();
  }
  return "";
}

struct Window {
  HANDLE h = nullptr;
  bool open(const std::string &browser, const std::string &url) {
    const fs::path profile = env_path(L"LOCALAPPDATA") / "kepyur-desktop" / "browser-profile";
    std::error_code ec;
    fs::create_directories(profile, ec);
    std::wstring cmd = L"\"" + fs::path(browser).wstring() + L"\" --app=" + fs::path(url).wstring() + L" \"--user-data-dir=" +
                       profile.wstring() + L"\" --no-first-run --no-default-browser-check --window-size=1280,800 "
                       L"--disable-background-timer-throttling --disable-renderer-backgrounding "
                       L"--disable-backgrounding-occluded-windows";
    STARTUPINFOW si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) return false;
    CloseHandle(pi.hThread);
    h = pi.hProcess;
    return true;
  }
  bool exited() { return !h || WaitForSingleObject(h, 0) == WAIT_OBJECT_0; }
  void kill() {
    if (h && !exited()) TerminateProcess(h, 0);
  }
};

fs::path exe_path() {
  wchar_t b[32768];
  const DWORD n = GetModuleFileNameW(nullptr, b, 32768);
  return fs::path(std::wstring(b, n));
}
#else
std::string find_browser(const std::string &given) {
  if (!given.empty()) return given;
  for (const char *b : {"google-chrome", "google-chrome-stable", "chromium", "chromium-browser", "microsoft-edge", "brave-browser"}) {
    const std::string cmd = std::string("command -v ") + b + " >/dev/null 2>&1";
    if (std::system(cmd.c_str()) == 0) return b;
  }
  return "";
}

struct Window {
  pid_t pid = -1;
  bool gone = false;
  bool open(const std::string &browser, const std::string &url) {
    const char *xdg = std::getenv("XDG_DATA_HOME");
    const fs::path base = xdg && *xdg ? fs::path(xdg) : fs::path(std::getenv("HOME") ? std::getenv("HOME") : "/tmp") / ".local/share";
    const fs::path profile = base / "kepyur-desktop" / "browser-profile";
    std::error_code ec;
    fs::create_directories(profile, ec);
    pid = fork();
    if (pid == 0) {
      const std::string app = "--app=" + url, dir = "--user-data-dir=" + profile.string();
      execlp(browser.c_str(), browser.c_str(), app.c_str(), dir.c_str(), "--no-first-run", "--no-default-browser-check",
             "--class=kepyur", "--window-size=1280,800", "--disable-background-timer-throttling",
             "--disable-renderer-backgrounding", "--disable-backgrounding-occluded-windows", static_cast<char *>(nullptr));
      _exit(127);
    }
    return pid > 0;
  }
  bool exited() {
    if (pid <= 0 || gone) return true;
    if (waitpid(pid, nullptr, WNOHANG) == pid) gone = true;
    return gone;
  }
  void kill() {
    if (!exited()) ::kill(pid, SIGTERM);
  }
};

fs::path exe_path() {
  std::error_code ec;
  return fs::read_symlink("/proc/self/exe", ec);
}
#endif

}  // namespace

int main(int argc, char **argv) {
#ifdef _WIN32
  // WinUSB's RAW_IO on the adapter's stream endpoint (libusb built with it: cmake/libusb_windows.cmake); a
  // KEPYUR_RAW_IO already set wins ("0": off, to compare)
  if (!std::getenv("KEPYUR_RAW_IO")) _putenv("KEPYUR_RAW_IO=84");
  std::fprintf(stderr, "kp_desktop: WinUSB RAW_IO on endpoints: %s\n", *std::getenv("KEPYUR_RAW_IO") ? std::getenv("KEPYUR_RAW_IO") : "none");
#endif
  std::string browser;
  bool no_browser = false, verbose = false, console = false, debug = false;
  // the page: site/ beside the program (the Windows package), else build/web/site (build/desktop/kp_desktop)
  const fs::path here = exe_path().parent_path();
  g_site = fs::exists(here / "site" / "index.html") ? here / "site" : here / ".." / "web" / "site";
  for (int i = 1; i < argc; i++) {
    const std::string k = argv[i];
    auto v = [&]() -> const char * {
      if (i + 1 >= argc) {
        std::fprintf(stderr, "%s needs a value\n", k.c_str());
        std::exit(2);
      }
      return argv[++i];
    };
    if (k == "--port") g_port = std::atoi(v());
    else if (k == "--site") g_site = v();
    else if (k == "--browser") browser = v();
    else if (k == "--no-browser") no_browser = true;
    else if (k == "--console") console = true;
    else if (k == "--debug") debug = true;
    else if (k == "-v") verbose = true;
    else {
      std::fprintf(stderr, "usage: kp_desktop [--port 47800] [--site DIR] [--browser PATH] [--no-browser] [--console] [--debug] [-v]\n");
      return 2;
    }
  }
  {
    std::error_code ec;
    const fs::path c = fs::weakly_canonical(g_site, ec);
    if (!ec) g_site = c;
  }
  if (!fs::exists(g_site / "index.html")) {
    std::fprintf(stderr, "kp_desktop: no page at %s (build it: scripts/build-desktop-gui.sh, or npm ci && npm run build in web/app)\n",
                 g_site.string().c_str());
    return 1;
  }
  kp::set_log_debug(verbose);
  signal(SIGINT, [](int) { g_stop = true; });
  signal(SIGTERM, [](int) { g_stop = true; });
#ifdef _WIN32
  WSADATA wsa;
  if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
    std::fprintf(stderr, "kp_desktop: WSAStartup failed\n");
    return 1;
  }
  // the console window closed (or Ctrl-Break): stop as on Ctrl-C, so the adapter is closed properly
  SetConsoleCtrlHandler([](DWORD) -> BOOL { g_stop = true; std::this_thread::sleep_for(std::chrono::seconds(3)); return TRUE; }, TRUE);
#else
  signal(SIGPIPE, SIG_IGN);
#endif

  // the port stays the same from run to run where it can: the page's settings (localStorage) are kept per port
  const sock_t ls = socket(AF_INET, SOCK_STREAM, 0);
#ifndef _WIN32  // (Windows' SO_REUSEADDR would let a second copy take the same port)
  const int one = 1;
  setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
#endif
  sockaddr_in a{};
  a.sin_family = AF_INET;
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  bool bound = false;
  for (int tries = 0; tries < 10 && !bound; tries++, g_port++) {
    a.sin_port = htons(static_cast<uint16_t>(g_port));
    bound = bind(ls, reinterpret_cast<sockaddr *>(&a), sizeof a) == 0;
    if (bound) break;
  }
  if (!bound || listen(ls, 16) != 0) {
    std::perror("kp_desktop: bind");
    return 1;
  }
  const std::string url = "http://127.0.0.1:" + std::to_string(g_port) + "/?native" + (debug ? "&debug" : "");

  g_radio = std::make_unique<kp::Radio>(on_frame);
  kp::set_log_sink(log_sink);
  std::vector<std::thread> threads;
  threads.emplace_back(command_loop);
  threads.emplace_back(status_loop);
  threads.emplace_back(osd_loop);
  threads.emplace_back(usb_loop);
  threads.emplace_back(frame_sender);
  std::thread([ls] {
    for (;;) {
      const sock_t fd = accept(ls, nullptr, nullptr);
      if (fd == kBadSock) {
        if (g_stop) return;
        continue;
      }
      std::thread(serve, fd).detach();
    }
  }).detach();

  std::fprintf(stderr, "kp_desktop: %s (page from %s)\n", url.c_str(), g_site.string().c_str());
  Window win;
  bool have_win = false;
  if (!no_browser) {
    const std::string b = find_browser(browser);
    if (b.empty()) {
      std::fprintf(stderr, "kp_desktop: no Chrome/Chromium/Edge found (--browser PATH); open %s yourself\n", url.c_str());
    } else {
      have_win = win.open(b, url);
      std::fprintf(stderr, "kp_desktop: window: %s: %s\n", b.c_str(), have_win ? "started" : "could not start");
    }
  }
#ifdef _WIN32
  // started by a double click (the console is this program's alone): hide it once the window is up
  DWORD procs[2];
  if (have_win && !console && GetConsoleProcessList(procs, 2) == 1) ShowWindow(GetConsoleWindow(), SW_HIDE);
#else
  (void)console;
#endif
  // Ends on Ctrl-C, or once the window is closed: its browser process gone and no page connected for 3 s (a
  // browser that handed the window to one already running for this profile exits at once; the page then decides).
  g_last_client_ms = now_ms() + 5000;  // the page gets a few seconds to load first
  while (!g_stop) {
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    if (have_win && win.exited() && g_clients == 0 && now_ms() - g_last_client_ms > 3000) break;
  }
  g_stop = true;
  if (have_win) win.kill();
  g_qcv.notify_all();
  g_fcv.notify_all();
  for (auto &t : threads) t.join();
  kp::set_log_sink(nullptr);
  g_radio->close();
  close_sock(ls);
#ifdef _WIN32
  WSACleanup();
#endif
  std::fprintf(stderr, "kp_desktop: closed\n");
  return 0;
}
