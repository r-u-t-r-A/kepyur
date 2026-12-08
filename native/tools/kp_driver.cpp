// Kepyur-driver.exe: sets up kepyur's adapters' driver on Windows (Kepyur.exe starts it, Windows asks the user for
// administrator rights once; its manifest, kp_driver.manifest, asks for them). It replaces the Zadig steps:
//
//   install  every adapter plugged in that is not on kepyur's WinUSB package gets it: an INF for exactly its USB ID
//            that installs Windows' own WinUSB, ranked above the Realtek Wi-Fi driver (windrv_logic.h), with a
//            catalog signed by a certificate made here for this PC only (its private key is deleted right after
//            signing; the certificate goes in the machine's Root and TrustedPublisher stores, as Zadig's does).
//            Windows then keeps WinUSB on a replug, a reboot and Windows Update, and puts it on by itself on another
//            port. The old device installation lock (earlier versions) comes off: it blocked Zadig too.
//   repair   the same (kept for older pages).
//   undo     kepyur's packages and certificates removed, every instance of the adapters not on a Wi-Fi driver
//            uninstalled, a hardware rescan: Windows gives them their Wi-Fi driver again.
//   status   what Kepyur.exe shows (it reads the same itself, without administrator rights).
//   package  only makes and signs the package for 0bda:b812 (or --id VVVV:PPPP) in %ProgramData%\Kepyur\driver,
//            installs nothing (for checking it: Get-AuthenticodeSignature, pnputil /add-driver).
//
//   Kepyur-driver.exe install|repair|undo|status|package [--instance ID] [--id VVVV:PPPP] [--out FILE] [--log FILE]
//
// The result is one JSON object ({"ok","msg","reboot","adapters","lock","setupapi"}) on stdout or in --out; the
// steps go to --log (default %LOCALAPPDATA%\Kepyur\driver.log) and stderr.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#ifndef UNICODE
#define UNICODE  // newdev.h's DiInstallDevice takes the W driver data only then
#endif
#include <windows.h>
#include <wincrypt.h>  // (before mscat.h, which needs it; WIN32_LEAN_AND_MEAN leaves it out of windows.h)
#include <cfgmgr32.h>
#include <mscat.h>
#include <newdev.h>
#include <setupapi.h>
#include <shlobj.h>

#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cwchar>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "windrv.h"

using namespace kp::windrv;

namespace {

FILE *g_log = nullptr;

void say(const char *fmt, ...) __attribute__((format(gnu_printf, 1, 2)));
void say(const char *fmt, ...) {
  char line[2048];
  va_list ap;
  va_start(ap, fmt);
  std::vsnprintf(line, sizeof line, fmt, ap);
  va_end(ap);
  SYSTEMTIME t;
  GetLocalTime(&t);
  std::fprintf(stderr, "%s\n", line);
  if (g_log) {
    std::fprintf(g_log, "%04d-%02d-%02d %02d:%02d:%02d %s\n", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, line);
    std::fflush(g_log);
  }
}

std::string err_text(DWORD e) {
  wchar_t *buf = nullptr;
  FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, e, 0,
                 reinterpret_cast<wchar_t *>(&buf), 0, nullptr);
  std::string s = buf ? narrow(buf) : "";
  if (buf) LocalFree(buf);
  while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ' || s.back() == '.')) s.pop_back();
  char hex[16];
  std::snprintf(hex, sizeof hex, "0x%08lX", e);
  return std::string(hex) + (s.empty() ? "" : " " + s);
}

// ---- the old lock (windrv_logic.h): only kepyur's own entries come off ----

HKEY create_key(const wchar_t *path) {
  HKEY k = nullptr;
  if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, path, 0, nullptr, 0, KEY_ALL_ACCESS | KEY_WOW64_64KEY, nullptr, &k, nullptr) !=
      ERROR_SUCCESS)
    return nullptr;
  return k;
}

/** Takes kepyur's entries for ids off the list (and its record of them). */
void unlock(const std::vector<std::string> &ids) {
  const Lock l = read_lock();
  std::vector<std::string> mine;
  for (const auto &id : ids)
    for (const auto &o : l.ours)
      if (iequal(o, id)) mine.push_back(o);
  if (mine.empty()) return;
  HKEY list = create_key(kDenyListKey), rec = create_key(kOursKey);
  for (const auto &n : lock_removals(l.entries, mine)) {
    RegDeleteValueW(list, widen(n).c_str());
    say("lock: removed entry %s", n.c_str());
  }
  for (const auto &id : mine) RegDeleteValueW(rec, widen(id).c_str());
  // the list empty and the flag ours: off again, as it was before kepyur
  const Lock after = read_lock();
  if (after.entries.empty() && after.set_flag) {
    if (HKEY r = create_key(kRestrictionsKey)) {
      RegDeleteValueW(r, L"DenyDeviceIDs");
      RegDeleteValueW(r, L"DenyDeviceIDsRetroactive");
      RegCloseKey(r);
    }
    RegDeleteValueW(rec, L"SetFlag");
    say("lock: off (no entries left)");
  }
  RegCloseKey(list);
  RegCloseKey(rec);
}

// ---- one device ----

// newdev.dll's DiUninstallDevice (Windows 7+; not in MinGW's import library) and UpdateDriverForPlugAndPlayDevicesW:
// looked up at run time
using DiUninstallDeviceFn = BOOL(WINAPI *)(HWND, HDEVINFO, PSP_DEVINFO_DATA, DWORD, PBOOL);
using UpdateDriverFn = BOOL(WINAPI *)(HWND, LPCWSTR, LPCWSTR, DWORD, PBOOL);
template <typename F>
F newdev(const char *name) {
  static HMODULE m = LoadLibraryExW(L"newdev.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
  return m ? reinterpret_cast<F>(reinterpret_cast<void *>(GetProcAddress(m, name))) : nullptr;
}

struct DevHandle {
  HDEVINFO set = INVALID_HANDLE_VALUE;
  SP_DEVINFO_DATA dd{};
  explicit DevHandle(const std::string &instance) {
    set = SetupDiCreateDeviceInfoList(nullptr, nullptr);
    dd.cbSize = sizeof dd;
    if (set != INVALID_HANDLE_VALUE && !SetupDiOpenDeviceInfoW(set, widen(instance).c_str(), nullptr, 0, &dd)) {
      SetupDiDestroyDeviceInfoList(set);
      set = INVALID_HANDLE_VALUE;
    }
  }
  ~DevHandle() {
    if (set != INVALID_HANDLE_VALUE) SetupDiDestroyDeviceInfoList(set);
  }
  bool ok() const { return set != INVALID_HANDLE_VALUE; }
};

// ---- the package's signature: a certificate for this PC only ----

const wchar_t kCertName[] = L"Kepyur WinUSB driver (made on this PC)";
const wchar_t kCsp[] = MS_ENH_RSA_AES_PROV_W;

// mssign32.dll's SignerSignEx (what signtool uses; no MinGW header): its structures, as Microsoft documents them
struct SignerFileInfo { DWORD cbSize; LPCWSTR pwszFileName; HANDLE hFile; };
struct SignerSubjectInfo { DWORD cbSize; DWORD *pdwIndex; DWORD dwSubjectChoice; SignerFileInfo *pSignerFileInfo; };
struct SignerCertStoreInfo { DWORD cbSize; PCCERT_CONTEXT pSigningCert; DWORD dwCertPolicy; HCERTSTORE hCertStore; };
struct SignerCert { DWORD cbSize; DWORD dwCertChoice; SignerCertStoreInfo *pCertStoreInfo; HWND hwnd; };
struct SignerSignatureInfo {
  DWORD cbSize;
  ALG_ID algidHash;
  DWORD dwAttrChoice;
  void *pAttrAuthcode;
  PCRYPT_ATTRIBUTES psAuthenticated, psUnauthenticated;
};
struct SignerContext { DWORD cbSize, cbBlob; BYTE *pbBlob; };
using SignerSignExFn = HRESULT(WINAPI *)(DWORD, SignerSubjectInfo *, SignerCert *, SignerSignatureInfo *, void *, LPCWSTR,
                                         PCRYPT_ATTRIBUTES, void *, SignerContext **);
using SignerFreeSignerContextFn = HRESULT(WINAPI *)(SignerContext *);
constexpr DWORD kSignerSubjectFile = 1, kSignerCertStore = 2, kSignerCertPolicyChain = 2, kSignerNoAttr = 0;

HCERTSTORE machine_store(const wchar_t *name) {
  return CertOpenStore(CERT_STORE_PROV_SYSTEM_W, 0, 0, CERT_SYSTEM_STORE_LOCAL_MACHINE, name);
}

/** Every certificate of kepyur's from the machine's Root and TrustedPublisher stores; how many went. */
int remove_certs() {
  int n = 0;
  for (const wchar_t *store : {L"Root", L"TrustedPublisher"}) {
    HCERTSTORE s = machine_store(store);
    if (!s) continue;
    while (PCCERT_CONTEXT c = CertFindCertificateInStore(s, X509_ASN_ENCODING, 0, CERT_FIND_SUBJECT_STR_W, kCertName, nullptr)) {
      if (!CertDeleteCertificateFromStore(c)) break;  // (it frees c)
      n++;
    }
    CertCloseStore(s, 0);
  }
  return n;
}

/** Signs the catalog with a new certificate for this PC only, which goes in the machine's Root and TrustedPublisher
 *  stores; the private key is deleted afterwards, so nothing else can ever be signed with it. "" when done. */
std::string sign_catalog(const std::wstring &cat) {
  wchar_t guid[64];
  GUID g;
  CoCreateGuid(&g);
  StringFromGUID2(g, guid, 64);
  const std::wstring container = std::wstring(L"Kepyur-driver-") + guid;
  HCRYPTPROV prov = 0;
  if (!CryptAcquireContextW(&prov, container.c_str(), kCsp, PROV_RSA_AES, CRYPT_NEWKEYSET | CRYPT_MACHINE_KEYSET))
    return "could not make a signing key: " + err_text(GetLastError());
  std::string err;
  HCRYPTKEY key = 0;
  PCCERT_CONTEXT cert = nullptr;
  do {
    if (!CryptGenKey(prov, AT_SIGNATURE, (2048u << 16), &key)) {
      err = "could not make a signing key: " + err_text(GetLastError());
      break;
    }
    // subject = issuer = kCertName, code signing only, valid for 10 years
    const std::wstring dn = std::wstring(L"CN=\"") + kCertName + L"\"";
    BYTE name[512];
    DWORD nlen = sizeof name;
    if (!CertStrToNameW(X509_ASN_ENCODING, dn.c_str(), CERT_X500_NAME_STR, nullptr, name, &nlen, nullptr)) {
      err = "could not name the certificate: " + err_text(GetLastError());
      break;
    }
    CERT_NAME_BLOB nb{nlen, name};
    LPSTR usage[] = {const_cast<LPSTR>(szOID_PKIX_KP_CODE_SIGNING)};
    CERT_ENHKEY_USAGE eku{1, usage};
    BYTE eku_der[64];
    DWORD eku_len = sizeof eku_der;
    if (!CryptEncodeObject(X509_ASN_ENCODING, X509_ENHANCED_KEY_USAGE, &eku, eku_der, &eku_len)) {
      err = "could not make the certificate: " + err_text(GetLastError());
      break;
    }
    CERT_EXTENSION ext{const_cast<LPSTR>(szOID_ENHANCED_KEY_USAGE), FALSE, {eku_len, eku_der}};
    CERT_EXTENSIONS exts{1, &ext};
    CRYPT_KEY_PROV_INFO kpi{const_cast<LPWSTR>(container.c_str()), const_cast<LPWSTR>(kCsp), PROV_RSA_AES,
                            CRYPT_MACHINE_KEYSET, 0, nullptr, AT_SIGNATURE};
    CRYPT_ALGORITHM_IDENTIFIER alg{const_cast<LPSTR>(szOID_RSA_SHA256RSA), {}};
    SYSTEMTIME from, to;
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER t{{ft.dwLowDateTime, ft.dwHighDateTime}};
    t.QuadPart -= 24ull * 3600 * 10000000;  // a day back: a clock slightly behind still finds it valid
    ft = {t.LowPart, t.HighPart};
    FileTimeToSystemTime(&ft, &from);
    to = from;
    to.wYear += 10;
    if (to.wMonth == 2 && to.wDay == 29) to.wDay = 28;
    cert = CertCreateSelfSignCertificate(prov, &nb, 0, &kpi, &alg, &from, &to, &exts);
    if (!cert) {
      err = "could not make the certificate: " + err_text(GetLastError());
      break;
    }
    const auto sign = reinterpret_cast<SignerSignExFn>(reinterpret_cast<void *>(
        GetProcAddress(LoadLibraryExW(L"mssign32.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32), "SignerSignEx")));
    const auto free_ctx = reinterpret_cast<SignerFreeSignerContextFn>(reinterpret_cast<void *>(
        GetProcAddress(GetModuleHandleW(L"mssign32.dll"), "SignerFreeSignerContext")));
    if (!sign) {
      err = "this Windows has no SignerSignEx (mssign32.dll)";
      break;
    }
    DWORD index = 0;
    SignerFileInfo fi{sizeof fi, cat.c_str(), nullptr};
    SignerSubjectInfo si{sizeof si, &index, kSignerSubjectFile, &fi};
    SignerCertStoreInfo csi{sizeof csi, cert, kSignerCertPolicyChain, nullptr};
    SignerCert sc{sizeof sc, kSignerCertStore, &csi, nullptr};
    SignerSignatureInfo sig{sizeof sig, CALG_SHA_256, kSignerNoAttr, nullptr, nullptr, nullptr};
    SignerContext *ctx = nullptr;
    const HRESULT hr = sign(0, &si, &sc, &sig, nullptr, nullptr, nullptr, nullptr, &ctx);
    if (ctx && free_ctx) free_ctx(ctx);
    if (FAILED(hr)) {
      err = "could not sign the driver package: " + err_text(static_cast<DWORD>(hr));
      break;
    }
    // trusted as a root and as a driver publisher: Windows installs the package without asking
    for (const wchar_t *store : {L"Root", L"TrustedPublisher"}) {
      HCERTSTORE s = machine_store(store);
      const bool ok = s && CertAddEncodedCertificateToStore(s, X509_ASN_ENCODING, cert->pbCertEncoded, cert->cbCertEncoded,
                                                            CERT_STORE_ADD_REPLACE_EXISTING, nullptr);
      if (!ok) err = "could not add the certificate to the " + narrow(store) + " store: " + err_text(GetLastError());
      if (s) CertCloseStore(s, 0);
      if (!ok) break;
    }
    if (err.empty()) say("  signed with a new certificate \"%s\" (added to Root and TrustedPublisher)", narrow(kCertName).c_str());
  } while (false);
  if (cert) CertFreeCertificateContext(cert);
  if (key) CryptDestroyKey(key);
  CryptReleaseContext(prov, 0);
  HCRYPTPROV gone = 0;  // the private key: deleted
  CryptAcquireContextW(&gone, container.c_str(), kCsp, PROV_RSA_AES, CRYPT_DELETEKEYSET | CRYPT_MACHINE_KEYSET);
  return err;
}

// ---- the package ----

std::wstring package_dir(uint16_t vid, uint16_t pid) {
  wchar_t *p = nullptr;
  std::wstring dir;
  if (SHGetKnownFolderPath(FOLDERID_ProgramData, 0, nullptr, &p) == S_OK) dir = p;
  if (p) CoTaskMemFree(p);
  if (dir.empty()) {
    wchar_t env[MAX_PATH];
    if (const DWORD n = GetEnvironmentVariableW(L"ProgramData", env, MAX_PATH); n > 0 && n < MAX_PATH) dir = env;
  }
  if (dir.empty()) return {};
  const std::wstring kep = dir + L"\\Kepyur", drv = kep + L"\\driver", pkg = drv + L"\\" + widen(package_name(vid, pid));
  for (const auto &d : {kep, drv, pkg}) CreateDirectoryW(d.c_str(), nullptr);
  return pkg;
}

bool write_file(const std::wstring &path, const std::string &text) {
  std::ofstream f(std::filesystem::path(path), std::ios::binary | std::ios::trunc);
  f << text;
  return static_cast<bool>(f);
}

void parse_error(DWORD area, DWORD error, WCHAR *line) {
  say("  catalog definition: error %lu/0x%08lX at \"%s\"", area, error, line ? narrow(line).c_str() : "");
}

/** Writes the INF, makes its catalog and signs it, in %ProgramData%\Kepyur\driver\kepyur_vvvv_pppp. The INF's
 *  path, or "" (why in err). */
std::wstring make_package(uint16_t vid, uint16_t pid, std::string &err) {
  const std::wstring dir = package_dir(vid, pid);
  if (dir.empty()) {
    err = "no ProgramData folder";
    return {};
  }
  const std::wstring base = dir + L"\\" + widen(package_name(vid, pid));
  SYSTEMTIME t;
  GetLocalTime(&t);
  char date[16];
  std::snprintf(date, sizeof date, "%02u/%02u/%04u", t.wMonth, t.wDay, t.wYear);
  const Adapter *a = find_adapter(vid, pid);
  if (!write_file(base + L".inf", package_inf(vid, pid, a ? a->name : "RTL8812BU", date, narrow(kInterfaceGuid))) ||
      !write_file(base + L".cdf", package_cdf(narrow(dir), vid, pid))) {
    err = "could not write the driver package to " + narrow(dir);
    return {};
  }
  DeleteFileW((base + L".cat").c_str());
  std::wstring cdf = base + L".cdf";
  CRYPTCATCDF *c = CryptCATCDFOpen(cdf.data(), parse_error);
  if (!c) {
    err = "could not make the driver package's catalog: " + err_text(GetLastError());
    return {};
  }
  CRYPTCATMEMBER *m = nullptr;
  for (LPWSTR tag = nullptr; (tag = CryptCATCDFEnumMembersByCDFTagEx(c, tag, parse_error, &m, TRUE, nullptr));) {
  }
  CryptCATCDFClose(c);
  if (GetFileAttributesW((base + L".cat").c_str()) == INVALID_FILE_ATTRIBUTES) {
    err = "could not make the driver package's catalog";
    return {};
  }
  say("  package written: %s.inf/.cat", narrow(base).c_str());
  err = sign_catalog(base + L".cat");
  return err.empty() ? base + L".inf" : std::wstring();
}

/** Windows' copies of kepyur's package for vid:pid in its driver store ("oem12.inf"). */
std::vector<std::wstring> store_packages(uint16_t vid, uint16_t pid) {
  std::vector<std::wstring> out;
  WIN32_FIND_DATAW fd;
  HANDLE h = FindFirstFileW((windows_dir() + L"\\INF\\oem*.inf").c_str(), &fd);
  if (h == INVALID_HANDLE_VALUE) return out;
  do {
    if (is_package_file(fd.cFileName, vid, pid)) out.push_back(fd.cFileName);
  } while (FindNextFileW(h, &fd));
  FindClose(h);
  return out;
}

void remove_packages(uint16_t vid, uint16_t pid) {
  for (const auto &oem : store_packages(vid, pid)) {
    const bool ok = SetupUninstallOEMInfW(oem.c_str(), SUOI_FORCEDELETE, nullptr);
    say("  driver store: %s %s%s", narrow(oem).c_str(), ok ? "removed" : "not removed: ", ok ? "" : err_text(GetLastError()).c_str());
  }
}

/** Kepyur's WinUSB package on every adapter plugged in with this ID: the one already in the driver store, else (or
 *  if that fails) a new one. "" when done, else why not. */
std::string install_package(uint16_t vid, uint16_t pid, bool &reboot) {
  const std::string id = hardware_id(vid, pid);
  const auto update = newdev<UpdateDriverFn>("UpdateDriverForPlugAndPlayDevicesW");
  if (!update) return "this Windows has no UpdateDriverForPlugAndPlayDevices (newdev.dll)";
  auto put_on = [&](const std::wstring &inf) -> std::string {
    BOOL rb = FALSE;
    if (!update(nullptr, widen(id).c_str(), inf.c_str(), INSTALLFLAG_FORCE, &rb)) return err_text(GetLastError());
    reboot |= rb != FALSE;
    return {};
  };
  for (const auto &oem : store_packages(vid, pid)) {
    say("install %s: the package already in the driver store (%s)", id.c_str(), narrow(oem).c_str());
    const std::string e = put_on(windows_dir() + L"\\INF\\" + oem);
    if (e.empty()) return {};
    say("  failed: %s; making a new one", e.c_str());
    break;
  }
  remove_packages(vid, pid);
  say("install %s: a new package", id.c_str());
  std::string err;
  const std::wstring inf = make_package(vid, pid, err);
  if (inf.empty()) return err;
  const std::string e = put_on(inf);
  if (!e.empty()) return "WinUSB did not install: " + e;
  say("  WinUSB installed%s", reboot ? " (Windows wants a restart)" : "");
  return {};
}

/** Takes WinUSB off one adapter instance (plugged in or remembered): Windows sets it up again when it is seen. */
std::string uninstall(const Device &d, bool &reboot) {
  say("uninstall: %s (driver \"%s\"%s)", d.instance.c_str(), d.service.c_str(), d.present ? "" : ", not plugged in");
  DevHandle h(d.instance);
  if (!h.ok()) return "could not open the device: " + err_text(GetLastError());
  if (HKEY k = SetupDiOpenDevRegKey(h.set, &h.dd, DICS_FLAG_GLOBAL, 0, DIREG_DEV, KEY_SET_VALUE); k != INVALID_HANDLE_VALUE) {
    RegDeleteValueW(k, L"DeviceInterfaceGUIDs");
    RegCloseKey(k);
  }
  const auto uninst = newdev<DiUninstallDeviceFn>("DiUninstallDevice");
  if (!uninst) return "this Windows has no DiUninstallDevice (newdev.dll)";
  BOOL rb = FALSE;
  if (!uninst(nullptr, h.set, &h.dd, 0, &rb)) return "could not uninstall: " + err_text(GetLastError());
  reboot |= rb != FALSE;
  return {};
}

void rescan() {
  DEVINST root;
  if (CM_Locate_DevNodeW(&root, nullptr, CM_LOCATE_DEVNODE_NORMAL) == CR_SUCCESS)
    CM_Reenumerate_DevNode(root, CM_REENUMERATE_SYNCHRONOUS);
}

/** The setupapi.dev.log section about this device's last install (why Windows refused or chose another driver). */
std::string setupapi_excerpt(const std::string &instance) {
  wchar_t w[MAX_PATH];
  const UINT n = GetWindowsDirectoryW(w, MAX_PATH);
  std::ifstream f(std::filesystem::path(std::wstring(w, n) + L"\\INF\\setupapi.dev.log"));
  if (!f) return {};
  std::vector<std::string> lines;
  std::string l;
  while (std::getline(f, l)) lines.push_back(l);
  const std::string id = upper(instance);
  for (size_t i = lines.size(); i-- > 0;) {
    if (upper(lines[i]).find(id) == std::string::npos) continue;
    size_t b = i;
    while (b > 0 && lines[b].rfind(">>>", 0) != 0) b--;
    std::string out;
    for (size_t k = b, m = 0; k < lines.size() && m < 120; k++, m++) {
      out += lines[k] + "\n";
      if (k > i && lines[k].rfind("<<<", 0) == 0) break;
    }
    return out;
  }
  return {};
}

// waits (up to ms) for the adapters to settle after an install or a rescan: no instance still without a state
std::vector<Device> settle(int ms) {
  std::vector<Device> devs;
  for (int t = 0; t <= ms; t += 250) {
    devs = adapters(read_lock());
    bool busy = false;
    for (const auto &d : devs) busy |= d.state == State::None;
    if (!busy) break;
    std::this_thread::sleep_for(std::chrono::milliseconds(250));
  }
  return devs;
}

struct Result {
  bool ok = true;
  std::string msg, setupapi;
  bool reboot = false;
};

bool set_up(const Device &d) { return d.state == State::WinUsb && d.package; }

Result do_install(const std::string &only) {
  Result r;
  // the old lock (earlier versions): off, it is not needed any more and it blocks every driver for the ID
  const Lock l0 = read_lock();
  unlock(l0.ours);
  std::vector<Device> todo, all = adapters(read_lock());
  if (all.empty()) {
    r.ok = false;
    r.msg = "No adapter is plugged in.";
    return r;
  }
  for (const auto &d : all)
    if (!set_up(d) && (only.empty() || iequal(d.instance, only))) todo.push_back(d);
  const Lock l1 = read_lock();
  for (const auto &d : todo)
    if (l1.has(hardware_id(d.vid, d.pid))) {
      r.ok = false;
      r.msg = "A device installation policy on this computer forbids drivers for " + hardware_id(d.vid, d.pid) +
              " (not Kepyur's: an administrator's, your organisation's, or one added by hand). Remove it first "
              "(gpedit.msc, or the registry key " + narrow(kDenyListKey) + ").";
      return r;
    }
  std::set<std::pair<uint16_t, uint16_t>> ids;
  for (const auto &d : todo) {
    say("set up: %s (%s, driver \"%s\" from %s, problem %u)", d.instance.c_str(), d.name.c_str(), d.service.c_str(),
        d.inf.empty() ? "-" : d.inf.c_str(), d.problem);
    ids.insert({d.vid, d.pid});
  }
  for (const auto &[vid, pid] : ids) {
    const std::string e = install_package(vid, pid, r.reboot);
    if (!e.empty()) {
      say("  failed: %s", e.c_str());
      r.ok = false;
      r.msg += (r.msg.empty() ? "" : " ") + e + ".";
    }
  }
  const auto now = settle(4000);
  for (const auto &d : todo)
    if (!r.ok) r.setupapi += setupapi_excerpt(d.instance);
  if (!r.ok) return r;
  bool all_ok = true;
  for (const auto &d : now) all_ok &= set_up(d);
  if (!all_ok && !r.reboot) {
    r.ok = false;
    r.msg = "WinUSB was installed, but the adapter does not show it yet. Unplug it and plug it back in.";
    for (const auto &d : now) r.setupapi += setupapi_excerpt(d.instance);
  } else {
    r.msg = todo.empty() ? "The adapter already has Kepyur's WinUSB driver." : "WinUSB is set up; Windows keeps it.";
    if (r.reboot) r.msg += " Restart Windows to finish.";
  }
  return r;
}

Result do_undo() {
  Result r;
  unlock(read_lock().ours);
  // the packages first: else Windows would put them straight back on (they rank first)
  for (const auto &a : kAdapters) remove_packages(a.vid, a.pid);
  // every instance Windows remembers (a serial-less adapter has one per port) that is not on its Wi-Fi driver
  for (const auto &d : adapters(read_lock(), false)) {
    if (d.state == State::Wifi) continue;
    const std::string e = uninstall(d, r.reboot);
    if (!e.empty()) {
      say("  failed: %s", e.c_str());
      r.ok = false;
      r.msg += (r.msg.empty() ? "" : " ") + e + ".";
    }
  }
  if (const int n = remove_certs()) say("certificates removed: %d", n);
  rescan();
  settle(6000);
  if (r.ok)
    r.msg = "The adapter is back on its Wi-Fi driver (if Windows has one for it: else it shows without a driver in "
            "Device Manager until Windows Update or the maker's installer brings one).";
  if (r.reboot) r.msg += " Restart Windows to finish.";
  return r;
}

std::wstring default_log() {
  wchar_t *p = nullptr;
  std::wstring dir;
  if (SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &p) == S_OK) dir = std::wstring(p) + L"\\Kepyur";
  if (p) CoTaskMemFree(p);
  if (dir.empty()) return {};
  CreateDirectoryW(dir.c_str(), nullptr);
  return dir + L"\\driver.log";
}

bool elevated() {
  HANDLE t;
  if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &t)) return false;
  TOKEN_ELEVATION e{};
  DWORD n = 0;
  const bool ok = GetTokenInformation(t, TokenElevation, &e, sizeof e, &n) && e.TokenIsElevated;
  CloseHandle(t);
  return ok;
}

}  // namespace

constexpr char kUsage[] =
    "usage: Kepyur-driver install|repair|undo|status|package [--instance ID] [--id VVVV:PPPP] [--out FILE] [--log FILE]\n";

int wmain(int argc, wchar_t **argv) {
  std::string op, only;
  uint16_t pkg_vid = 0x0bda, pkg_pid = 0xb812;
  std::wstring out, logp;
  for (int i = 1; i < argc; i++) {
    const std::wstring a = argv[i];
    if (a == L"--instance" && i + 1 < argc) only = narrow(argv[++i]);
    else if (a == L"--out" && i + 1 < argc) out = argv[++i];
    else if (a == L"--id" && i + 1 < argc) {
      unsigned v = 0, p = 0;
      if (std::swscanf(argv[++i], L"%x:%x", &v, &p) != 2) op = "?";
      pkg_vid = static_cast<uint16_t>(v), pkg_pid = static_cast<uint16_t>(p);
    }
    else if (a == L"--log" && i + 1 < argc) logp = argv[++i];
    else if (op.empty() && a[0] != L'-') op = narrow(a);
    else {
      std::fprintf(stderr, "%s", kUsage);
      return 2;
    }
  }
  if (op != "install" && op != "repair" && op != "undo" && op != "status" && op != "package") {
    std::fprintf(stderr, "%s", kUsage);
    return 2;
  }
  if (logp.empty()) logp = default_log();
  if (!logp.empty()) g_log = _wfopen(logp.c_str(), L"a");
  say("---- Kepyur-driver %s%s", op.c_str(), only.empty() ? "" : (" " + only).c_str());

  Result r;
  if (op != "status" && !elevated()) {
    r.ok = false;
    r.msg = "Kepyur-driver needs administrator rights (accept Windows' prompt).";
  } else if (op == "install" || op == "repair") {
    r = do_install(only);
  } else if (op == "undo") {
    r = do_undo();
  } else if (op == "package") {
    std::string err;
    const std::wstring inf = make_package(pkg_vid, pkg_pid, err);
    r.ok = !inf.empty();
    r.msg = r.ok ? "made " + narrow(inf) : err;
  } else {
    r.msg = "status";
  }
  const auto devs = adapters(read_lock());
  for (const auto &d : devs)
    say("  %s: %s (driver \"%s\" from %s%s, problem %u, port %s%s)", d.instance.c_str(), state_name(d.state),
        d.service.c_str(), d.inf.empty() ? "-" : d.inf.c_str(), d.package ? ", Kepyur's" : "", d.problem, d.port.c_str(),
        d.locked ? ", locked" : "");
  say("%s: %s", r.ok ? "done" : "FAILED", r.msg.c_str());

  const std::string json = "{\"ok\":" + std::string(r.ok ? "true" : "false") + ",\"msg\":" + json_str(r.msg) +
                           ",\"reboot\":" + (r.reboot ? "true" : "false") + ",\"log\":" + json_str(narrow(logp)) + "," +
                           json_body(devs, read_lock()) + ",\"setupapi\":" + json_str(r.setupapi) + "}";
  if (out.empty()) {
    std::printf("%s\n", json.c_str());
  } else if (FILE *f = _wfopen(out.c_str(), L"wb")) {
    std::fwrite(json.data(), 1, json.size(), f);
    std::fclose(f);
  }
  if (g_log) std::fclose(g_log);
  return r.ok ? 0 : 1;
}
