// WTDecrypter.cpp - War Thunder log helper (Windows GUI)
//
//   * .clog -> .txt          repeating-key XOR, algorithm and key from
//                            https://github.com/cyberofficial/clog-decrypter
//   * .dap  -> .report.txt   daProfiler "ring" / "spikes" capture analysis
//                            (format: da_profiler::save_dump, GaijinEntertainment/DagorEngine)
//
// One source file + WTDecrypter.rc (icon, lang/*.json), C++14 or newer, Win32 API only, no external libraries (own zlib inflater).
//
// Visual Studio: Empty Project -> add this file -> Release / x64 ->
//   Properties: Linker > System > SubSystem = Windows (/SUBSYSTEM:WINDOWS)
// Command line (Developer Command Prompt):
//   rc WTDecrypter.rc
//   cl /O2 /EHsc WTDecrypter.cpp WTDecrypter.res /link /SUBSYSTEM:WINDOWS
// MinGW-w64:
//   windres WTDecrypter.rc -O coff -o WTDecrypter_res.o
//   g++ -O2 -std=c++14 -municode -mwindows -static -o WTDecrypter.exe WTDecrypter.cpp WTDecrypter_res.o -lcomdlg32 -lole32 -luuid -lshell32 -ladvapi32 -ldwmapi -luxtheme
//
// This file is pure ASCII on purpose, so it compiles the same regardless of the
// source-file encoding settings. All UI texts are in lang/<code>.json (UTF-8).
//
// UI languages: Polski, English, Deutsch, Francais, Italiano, Espanol, Cestina,
// Slovencina, Russkij, Ukrainska. Chosen from the combo box in the window;
// the choice is stored in HKEY_CURRENT_USER\Software\WTDecrypter\Language
// (the light / dark / system theme next to it, in Theme).

#define _CRT_SECURE_NO_WARNINGS
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <richedit.h>
#include <dwmapi.h>
#include <uxtheme.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <map>
#include <stdexcept>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#ifdef _MSC_VER
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "uuid.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "uxtheme.lib")
#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' " \
                        "processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")
#endif

// ----------------------------------------------------------------------------
// logging (thread-safe: worker posts messages to the window)
// ----------------------------------------------------------------------------

enum LogLvl
{
  L_INFO = 0,
  L_OK,
  L_WARN,
  L_ERR,
  L_DETAIL
};

static HWND g_main = nullptr;
#define WM_APP_LOG (WM_APP + 1)
#define WM_APP_DONE (WM_APP + 2)

static void LOG(int lvl, const wchar_t *f, ...)
{
  wchar_t buf[4096];
  va_list ap;
  va_start(ap, f);
  vswprintf(buf, 4096, f, ap);
  va_end(ap);
  buf[4095] = 0;
  auto *s = new std::wstring(buf);
  if (!g_main || !PostMessageW(g_main, WM_APP_LOG, (WPARAM)lvl, (LPARAM)s))
    delete s;
}

static std::wstring to_w(const std::string &s)
{
  if (s.empty())
    return L"";
  int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), (int)s.size(), nullptr, 0);
  if (n <= 0) // not valid UTF-8: fall back to ANSI code page
  {
    n = MultiByteToWideChar(CP_ACP, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_ACP, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
  }
  std::wstring w(n, 0);
  MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
  return w;
}

static std::string to_u8(const std::wstring &w)
{
  if (w.empty())
    return "";
  int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
  std::string s(n, 0);
  WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), &s[0], n, nullptr, nullptr);
  return s;
}

static std::wstring errno_text(int e)
{
  const wchar_t *t = _wcserror(e);
  return t ? std::wstring(t) : std::wstring(L"?");
}

// ---- UI translations ----
// Each language has its own file, lang/<code>.json: {"KEY": "text", ...}.
// The files are compiled into the .exe (resources 200-209) and, when <exe folder>\lang\<code>.json
// exists, its entries replace the built-in ones at startup.
// X(key, printf placeholders): a text whose placeholders differ is rejected, because it would crash LOG().
#define UI_STRINGS(X) \
  X(LANG_NAME, "") \
  X(TAG_INFO, "") \
  X(TAG_OK, "") \
  X(TAG_WARN, "") \
  X(TAG_ERR, "") \
  X(ERR_SIZE, "") \
  X(ERR_MEM, "") \
  X(ERR_PARTIAL, "") \
  X(READFAIL, "ls") \
  X(DAP_LOADED, "f") \
  X(DAP_NOTDAP, "") \
  X(DAP_TRAILING, "d zu") \
  X(DAP_SEGBROKEN, "d ls") \
  X(DAP_SEGFLAGS, "x") \
  X(DAP_SEGPARTIAL, "d ls") \
  X(DAP_PROGRESS, "d") \
  X(DAP_DONE, "d f") \
  X(CLOG_START, "") \
  X(CLOG_EMPTY, "") \
  X(WRITEFAIL, "ls ls") \
  X(WRITE_HINT, "") \
  X(CLOG_SAVED, "ls f ls") \
  X(OVERWRITTEN, "") \
  X(CLOG_ALREADY, "") \
  X(CLOG_NOTTEXT, "") \
  X(DAP_ANALYZE, "zu zu zu") \
  X(REPORT_WRITEFAIL, "ls ls") \
  X(REPORT_SAVED, "ls ls") \
  X(DUMP_TIME, "ls ls") \
  X(FRAMES, "zu f f f f") \
  X(SPIKES, "f zu") \
  X(WORST, "f ls") \
  X(SPIKES_NOTE, "d") \
  X(NO_FRAMES, "") \
  X(FILE, "zu zu ls") \
  X(NOT_EXIST, "") \
  X(IS_DAP, "") \
  X(NOT_DAP, "") \
  X(NOMEM_FILE, "") \
  X(UNEXPECTED, "ls") \
  X(TIME, "f") \
  X(DONE_ERR, "d d f") \
  X(DONE_OK, "d f") \
  X(TITLE, "") \
  X(TITLE_BUSY, "") \
  X(OUTDIR_NEXT, "") \
  X(OUTDIR_ASK, "") \
  X(BUSY_WAIT, "") \
  X(OUTDIR_MISSING, "") \
  X(START_CLOG, "") \
  X(START_DAP, "") \
  X(START_DROP, "") \
  X(THREAD_FAIL, "") \
  X(DLG_FAIL, "") \
  X(FLT_CLOG, "") \
  X(FLT_DAP, "") \
  X(FLT_ALL, "") \
  X(DLG_TITLE_DAP, "") \
  X(DLG_TITLE_CLOG, "") \
  X(DLG_TITLE_DIR, "") \
  X(BTN_CLOG, "") \
  X(BTN_DAP, "") \
  X(BTN_SHOW, "") \
  X(BTN_CLEAR, "") \
  X(LBL_DIR, "") \
  X(BTN_PICK, "") \
  X(BTN_RESET, "") \
  X(LBL_SPIKEMS, "") \
  X(LBL_SPIKES, "") \
  X(CHK_OPEN, "") \
  X(LBL_LANG, "") \
  X(NO_OUTPUT, "") \
  X(OUTDIR_SET, "") \
  X(OUTDIR_RESET, "") \
  X(CLOSE_BUSY, "") \
  X(READY, "") \
  X(HINT1, "") \
  X(HINT2, "") \
  X(HINT3, "") \
  X(NO_RICH, "") \
  X(LANG_SET, "") \
  X(LANG_FILE_ERR, "ls ls") \
  X(LBL_THEME, "") \
  X(THEME_LIGHT, "") \
  X(THEME_DARK, "") \
  X(THEME_SYSTEM, "") \
  X(BTN_AI, "") \
  X(AI_COPIED, "f") \
  X(AI_FAIL, "") \
  X(AI_PROMPT, "") \
  X(AI_PROMPT_CLOG, "")

enum StrId
{
#define X(key, args) S_##key,
  UI_STRINGS(X)
#undef X
  S_COUNT
};

static const struct
{
  const wchar_t *key;
  const char *args;
} g_strInfo[S_COUNT] = {
#define X(key, args) {L## #key, args},
  UI_STRINGS(X)
#undef X
};

static const int LANG_COUNT = 10;
// the order must not change: the index is what the registry stores
static const wchar_t *const g_langCode[LANG_COUNT] = {L"pl", L"en", L"de", L"fr", L"it", L"es", L"cs", L"sk", L"ru", L"uk"};
static std::wstring g_str[S_COUNT][LANG_COUNT]; // filled by LoadTranslations(), read-only afterwards

static std::atomic<int> g_lang{1};
static const wchar_t *T(int id) { return g_str[id][g_lang.load()].c_str(); }


// ----------------------------------------------------------------------------
// file IO (wide paths -> Polish characters in folder names work)
// ----------------------------------------------------------------------------

static bool read_file(const std::wstring &path, std::vector<uint8_t> &out, std::wstring &err)
{
  FILE *f = _wfopen(path.c_str(), L"rb");
  if (!f)
  {
    err = errno_text(errno);
    return false;
  }
  _fseeki64(f, 0, SEEK_END);
  long long sz = _ftelli64(f);
  _fseeki64(f, 0, SEEK_SET);
  if (sz < 0)
  {
    fclose(f);
    err = T(S_ERR_SIZE);
    return false;
  }
  try
  {
    out.resize((size_t)sz);
  }
  catch (...)
  {
    fclose(f);
    err = T(S_ERR_MEM);
    return false;
  }
  size_t rd = sz ? fread(out.data(), 1, (size_t)sz, f) : 0;
  fclose(f);
  if (rd != (size_t)sz)
  {
    err = T(S_ERR_PARTIAL);
    return false;
  }
  return true;
}

static bool write_file(const std::wstring &path, const void *data, size_t n, std::wstring &err)
{
  FILE *f = _wfopen(path.c_str(), L"wb");
  if (!f)
  {
    err = errno_text(errno);
    return false;
  }
  errno = 0;
  size_t w = n ? fwrite(data, 1, n, f) : 0;
  int e = w != n ? errno : 0;
  if (fclose(f) != 0 || w != n)
  {
    err = errno_text(e ? e : errno);
    return false;
  }
  return true;
}

static bool file_exists(const std::wstring &p)
{
  DWORD a = GetFileAttributesW(p.c_str());
  return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

// ----------------------------------------------------------------------------
// translations: lang/<code>.json
// ----------------------------------------------------------------------------

// Minimal JSON reader for an object of strings.
struct LangJson
{
  const std::wstring &t;
  size_t p = 0;
  explicit LangJson(const std::wstring &text) : t(text) {}

  [[noreturn]] void fail() const
  {
    size_t end = std::min(p, t.size());
    throw std::runtime_error("line " + std::to_string(1 + std::count(t.begin(), t.begin() + end, L'\n')));
  }
  wchar_t peek()
  {
    while (p < t.size() && (t[p] == L' ' || t[p] == L'\t' || t[p] == L'\r' || t[p] == L'\n'))
      p++;
    return p < t.size() ? t[p] : L'\0';
  }
  void expect(wchar_t c)
  {
    if (peek() != c)
      fail();
    p++;
  }
  std::wstring str()
  {
    expect(L'"');
    std::wstring r;
    for (;;)
    {
      if (p >= t.size() || t[p] < 32)
        fail();
      wchar_t c = t[p++];
      if (c == L'"')
        return r;
      if (c == L'\\')
      {
        if (p >= t.size())
          fail();
        c = t[p++];
        switch (c)
        {
          case L'"': case L'\\': case L'/': break;
          case L'n': c = L'\n'; break;
          case L'r': c = L'\r'; break;
          case L't': c = L'\t'; break;
          case L'b': c = L'\b'; break;
          case L'f': c = L'\f'; break;
          case L'u':
          {
            unsigned v = 0;
            for (int i = 0; i < 4; i++, p++)
            {
              wchar_t h = p < t.size() ? t[p] : L'\0';
              int d = h >= L'0' && h <= L'9' ? h - L'0' : h >= L'a' && h <= L'f' ? h - L'a' + 10 : h >= L'A' && h <= L'F' ? h - L'A' + 10 : -1;
              if (d < 0)
                fail();
              v = v * 16 + (unsigned)d;
            }
            c = (wchar_t)v; // surrogate pairs are two \u escapes, exactly as in UTF-16
            break;
          }
          default: p--; fail();
        }
      }
      r += c;
    }
  }
  // calls f(key) for each member; f has to consume the value
  template <class F>
  void object(F f)
  {
    expect(L'{');
    if (peek() == L'}')
    {
      p++;
      return;
    }
    for (;;)
    {
      std::wstring key = str();
      expect(L':');
      f(key);
      if (peek() == L',')
      {
        p++;
        continue;
      }
      expect(L'}');
      return;
    }
  }
};

// "%.1f MB, %ls" -> "f ls"; "?" marks a broken placeholder
static std::string placeholders(const std::wstring &s)
{
  std::string r;
  for (size_t i = 0; i < s.size(); i++)
  {
    if (s[i] != L'%')
      continue;
    if (++i < s.size() && s[i] == L'%')
      continue;
    while (i < s.size() && ((s[i] >= L'0' && s[i] <= L'9') || s[i] == L'.'))
      i++;
    if (!r.empty())
      r += ' ';
    if (s.compare(i, 2, L"ls") == 0 || s.compare(i, 2, L"zu") == 0)
    {
      r += s[i] == L'l' ? "ls" : "zu";
      i++;
    }
    else if (i < s.size() && (s[i] == L'd' || s[i] == L'f' || s[i] == L'x'))
      r += (char)s[i];
    else
      r += '?';
  }
  return r;
}

struct LangProblem
{
  std::wstring file, what; // what = key, "line N" or a read error
};

static void ApplyTranslations(int lang, const std::string &utf8, const std::wstring &file, std::vector<LangProblem> &problems)
{
  std::wstring text = to_w(utf8);
  if (!text.empty() && text[0] == 0xFEFF) // BOM
    text.erase(0, 1);
  // collected first, so that a file with a syntax error changes nothing
  std::vector<std::pair<int, std::wstring>> entries;
  std::vector<LangProblem> bad;
  LangJson js(text);
  try
  {
    js.object([&](const std::wstring &key) {
      std::wstring v = js.str();
      int id = 0;
      while (id < S_COUNT && key != g_strInfo[id].key)
        id++;
      if (id == S_COUNT || placeholders(v) != g_strInfo[id].args)
        bad.push_back({file, key});
      else
        entries.emplace_back(id, v);
    });
    if (js.peek() || js.p < text.size())
      js.fail();
  }
  catch (const std::exception &ex)
  {
    problems.push_back({file, to_w(ex.what())});
    return;
  }
  for (auto &e : entries)
    g_str[e.first][lang] = e.second;
  problems.insert(problems.end(), bad.begin(), bad.end());
}

static const int IDR_LANG = 200; // resource id of the first language in WTDecrypter.rc, order as in g_langCode

static void LoadTranslations(std::vector<LangProblem> &problems)
{
  std::vector<wchar_t> exe(32768);
  DWORD n = GetModuleFileNameW(nullptr, exe.data(), (DWORD)exe.size());
  std::wstring dir(exe.data(), n);
  dir = dir.substr(0, dir.find_last_of(L'\\') + 1) + L"lang\\";
  for (int lang = 0; lang < LANG_COUNT; lang++)
  {
    std::wstring name = std::wstring(g_langCode[lang]) + L".json";
    HRSRC res = FindResourceW(nullptr, MAKEINTRESOURCEW(IDR_LANG + lang), (LPCWSTR)RT_RCDATA);
    HGLOBAL mem = res ? LoadResource(nullptr, res) : nullptr;
    const char *data = mem ? (const char *)LockResource(mem) : nullptr;
    if (data)
      ApplyTranslations(lang, std::string(data, SizeofResource(nullptr, res)), name, problems);

    std::wstring path = dir + name, err;
    std::vector<uint8_t> file;
    if (!file_exists(path))
      continue;
    if (read_file(path, file, err))
      ApplyTranslations(lang, std::string(file.begin(), file.end()), path, problems);
    else
      problems.push_back({path, err});
  }
  for (int id = 0; id < S_COUNT; id++) // gaps: English, then the bare key
  {
    if (g_str[id][1].empty())
      g_str[id][1] = g_strInfo[id].key;
    for (auto &s : g_str[id])
      if (s.empty())
        s = g_str[id][1];
  }
}

// ----------------------------------------------------------------------------
// shared helpers + decoders (same code as the console version)
// ----------------------------------------------------------------------------

static std::string fmt(const char *f, ...)
{
  char buf[2048];
  va_list ap;
  va_start(ap, f);
  vsnprintf(buf, sizeof(buf), f, ap);
  va_end(ap);
  return buf;
}

static std::string sanitize(std::string s)
{
  for (auto &c : s)
    if (c == '\n' || c == '\r' || c == '\t')
      c = ' ';
  size_t a = s.find_first_not_of(' ');
  size_t b = s.find_last_not_of(' ');
  if (a == std::string::npos)
    return "";
  return s.substr(a, b - a + 1);
}

static std::string ellipsize(const std::string &s, size_t n)
{
  if (s.size() <= n)
    return s;
  return s.substr(0, n - 3) + "...";
}

// ----------------------------------------------------------------------------
// 1) .clog decryption (repeating 128-byte XOR key)
// ----------------------------------------------------------------------------

static const uint8_t CLOG_KEY[128] = {
  130, 135, 151, 64,  141, 139, 70,  11,  187, 115, 148, 3,   229, 179, 131, 83,  105, 107, 131, 218, 149, 175,
  74,  35,  135, 229, 151, 172, 36,  88,  175, 54,  78,  225, 90,  249, 241, 1,   75,  177, 173, 182, 76,  76,
  250, 116, 40,  105, 194, 139, 17,  23,  213, 182, 71,  206, 179, 183, 205, 85,  254, 249, 193, 36,  255, 174,
  144, 46,  73,  108, 78,  9,   146, 129, 78,  103, 188, 107, 156, 222, 177, 15,  104, 186, 139, 128, 68,  5,
  135, 94,  243, 78,  254, 9,   151, 50,  192, 173, 159, 233, 187, 253, 77,  6,   145, 80,  137, 110, 224, 232,
  238, 153, 83,  0,   60,  166, 184, 34,  65,  50,  177, 189, 245, 40,  80,  224, 114, 174};

// ----------------------------------------------------------------------------
// 2) minimal zlib / DEFLATE decoder (RFC 1950/1951), puff-style
// ----------------------------------------------------------------------------

struct Inflater
{
  const uint8_t *in;
  size_t inLen, pos = 0;
  uint32_t bitbuf = 0;
  int bitcnt = 0;
  std::vector<uint8_t> &out;

  struct Huff
  {
    uint16_t count[16];
    uint16_t symbol[320];
  };

  Inflater(const uint8_t *p, size_t n, std::vector<uint8_t> &o) : in(p), inLen(n), out(o) {}

  uint32_t bits(int need)
  {
    uint32_t val = bitbuf;
    while (bitcnt < need)
    {
      if (pos >= inLen)
        throw std::runtime_error("inflate: unexpected end of data");
      val |= (uint32_t)in[pos++] << bitcnt;
      bitcnt += 8;
    }
    bitbuf = val >> need;
    bitcnt -= need;
    return val & ((1u << need) - 1);
  }

  int decode(const Huff &h)
  {
    int code = 0, first = 0, index = 0;
    for (int len = 1; len < 16; len++)
    {
      code |= (int)bits(1);
      int count = h.count[len];
      if (code - count < first)
        return h.symbol[index + (code - first)];
      index += count;
      first += count;
      first <<= 1;
      code <<= 1;
    }
    throw std::runtime_error("inflate: bad huffman code");
  }

  static void build(Huff &h, const uint8_t *length, int n)
  {
    memset(h.count, 0, sizeof(h.count));
    for (int s = 0; s < n; s++)
      h.count[length[s]]++;
    int left = 1; // an over-subscribed code (damaged data) would make decode() index out of bounds
    for (int len = 1; len < 16; len++)
    {
      left = left * 2 - h.count[len];
      if (left < 0)
        throw std::runtime_error("inflate: over-subscribed huffman code");
    }
    uint16_t offs[16];
    offs[1] = 0;
    for (int len = 1; len < 15; len++)
      offs[len + 1] = offs[len] + h.count[len];
    for (int s = 0; s < n; s++)
      if (length[s])
        h.symbol[offs[length[s]]++] = (uint16_t)s;
  }

  void codes(const Huff &lencode, const Huff &distcode)
  {
    static const uint16_t lbase[29] = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                                       31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
    static const uint8_t lext[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    static const uint16_t dbase[30] = {1,   2,   3,   4,   5,   7,    9,    13,   17,   25,   33,   49,   65,    97,    129,
                                       193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
    static const uint8_t dext[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
    for (;;)
    {
      int sym = decode(lencode);
      if (sym < 256)
        out.push_back((uint8_t)sym);
      else if (sym == 256)
        return;
      else
      {
        sym -= 257;
        if (sym >= 29)
          throw std::runtime_error("inflate: bad length symbol");
        size_t len = lbase[sym] + bits(lext[sym]);
        int ds = decode(distcode);
        if (ds >= 30)
          throw std::runtime_error("inflate: bad distance symbol");
        size_t dist = dbase[ds] + bits(dext[ds]);
        if (dist > out.size())
          throw std::runtime_error("inflate: distance too far back");
        size_t from = out.size() - dist;
        for (size_t i = 0; i < len; i++)
          out.push_back(out[from + i]);
      }
    }
  }

  void stored()
  {
    bitbuf = 0;
    bitcnt = 0;
    if (pos + 4 > inLen)
      throw std::runtime_error("inflate: truncated stored block");
    unsigned len = in[pos] | (in[pos + 1] << 8);
    unsigned nlen = in[pos + 2] | (in[pos + 3] << 8);
    pos += 4;
    if (len != (~nlen & 0xFFFF))
      throw std::runtime_error("inflate: stored block length mismatch");
    if (pos + len > inLen)
      throw std::runtime_error("inflate: truncated stored block");
    out.insert(out.end(), in + pos, in + pos + len);
    pos += len;
  }

  void fixed()
  {
    static Huff lc, dc;
    static bool init = false;
    if (!init)
    {
      uint8_t l[288];
      int s = 0;
      for (; s < 144; s++) l[s] = 8;
      for (; s < 256; s++) l[s] = 9;
      for (; s < 280; s++) l[s] = 7;
      for (; s < 288; s++) l[s] = 8;
      build(lc, l, 288);
      for (s = 0; s < 30; s++) l[s] = 5;
      build(dc, l, 30);
      init = true;
    }
    codes(lc, dc);
  }

  void dynamic()
  {
    static const uint8_t order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    int nlen = bits(5) + 257, ndist = bits(5) + 1, ncode = bits(4) + 4;
    if (nlen > 286 || ndist > 30)
      throw std::runtime_error("inflate: bad dynamic header");
    uint8_t lengths[320] = {0};
    for (int i = 0; i < ncode; i++)
      lengths[order[i]] = (uint8_t)bits(3);
    Huff lc, dc;
    build(lc, lengths, 19);
    int idx = 0;
    while (idx < nlen + ndist)
    {
      int sym = decode(lc);
      if (sym < 16)
        lengths[idx++] = (uint8_t)sym;
      else
      {
        uint8_t len = 0;
        int rep;
        if (sym == 16)
        {
          if (idx == 0)
            throw std::runtime_error("inflate: repeat with no previous length");
          len = lengths[idx - 1];
          rep = 3 + bits(2);
        }
        else if (sym == 17)
          rep = 3 + bits(3);
        else
          rep = 11 + bits(7);
        if (idx + rep > nlen + ndist)
          throw std::runtime_error("inflate: too many lengths");
        while (rep--)
          lengths[idx++] = len;
      }
    }
    build(lc, lengths, nlen);
    build(dc, lengths + nlen, ndist);
    codes(lc, dc);
  }

  // Inflates one zlib stream; returns bytes of input consumed (header + data + adler32).
  size_t run_zlib()
  {
    if (inLen < 2)
      throw std::runtime_error("zlib: too short");
    uint8_t cmf = in[0], flg = in[1];
    if ((cmf & 0x0F) != 8 || ((cmf << 8) | flg) % 31 != 0)
      throw std::runtime_error("zlib: bad header");
    if (flg & 0x20)
      throw std::runtime_error("zlib: preset dictionary not supported");
    pos = 2;
    int last;
    do
    {
      last = bits(1);
      int type = bits(2);
      if (type == 0) stored();
      else if (type == 1) fixed();
      else if (type == 2) dynamic();
      else throw std::runtime_error("inflate: bad block type");
    } while (!last);
    bitbuf = 0;
    bitcnt = 0; // drop to byte boundary
    pos += 4;   // adler32 (not verified)
    if (pos > inLen)
      pos = inLen;
    return pos;
  }
};

// ----------------------------------------------------------------------------
// 3) daProfiler .dap reader
// ----------------------------------------------------------------------------

static const uint32_t DAP_MAGIC = 0xC50FC50Fu;
static const uint16_t DAP_APP = 0xC50F;
static const uint16_t DAP_FLAG_ZLIB = 1 << 1;
static const uint64_t U64_MARK = ~0ull;

enum : uint16_t
{
  T_FrameDescBoard = 0,
  T_EventFrame = 1,
  T_UniqueName = 6,
  T_UniqueEventsBoard = 15,
  T_SummaryPack = 258,
  T_FramesPack = 259,
};

struct Rd
{
  const uint8_t *b;
  size_t o, end;
  Rd(const uint8_t *p, size_t s, size_t e) : b(p), o(s), end(e) {}
  void need(uint64_t n)
  {
    if (n > end - o) // not o + n: a damaged length could overflow
      throw std::runtime_error("dap: record overrun");
  }
  uint8_t u8() { need(1); return b[o++]; }
  int32_t i32() { need(4); int32_t v; memcpy(&v, b + o, 4); o += 4; return v; }
  int64_t i64() { need(8); int64_t v; memcpy(&v, b + o, 8); o += 8; return v; }
  uint64_t u64() { return (uint64_t)i64(); }
  float f32() { need(4); float v; memcpy(&v, b + o, 4); o += 4; return v; }
  uint64_t vlq_u()
  {
    uint64_t r = 0;
    int sh = 0;
    uint8_t x;
    do
    {
      x = u8();
      if (sh < 64)
        r |= (uint64_t)(x & 0x7F) << sh;
      sh += 7;
    } while (x & 0x80);
    return r;
  }
  int64_t vlq_i()
  {
    uint8_t x = u8();
    uint64_t r = x & 0x3F;
    bool neg = x & 0x40;
    bool cont = x & 0x80;
    int sh = 6;
    while (cont)
    {
      x = u8();
      cont = x & 0x80;
      if (sh < 64)
        r |= (uint64_t)(x & 0x7F) << sh;
      sh += 7;
    }
    return neg ? -(int64_t)r : (int64_t)r;
  }
  std::string sstr()
  {
    uint64_t n = vlq_u();
    need(n);
    std::string s((const char *)b + o, (size_t)n);
    o += (size_t)n;
    return s;
  }
};

struct ThreadInfo
{
  std::string name;
  int64_t tid;
  int32_t mask;
  bool gpu;
};

struct Scope // unique (name, src, thread, isGpu)
{
  std::string name, src;
  int thread; // index into Capture::threads
  bool gpu, wait;
  // totals
  uint64_t calls = 0;
  uint64_t inclTicks = 0, selfTicks = 0, maxTicks = 0;
};

struct Event
{
  uint64_t s, e;
  uint32_t scope;
  uint16_t depth;
  uint8_t idle; // synthetic placeholder span of an idle thread
};

struct UniqueEv
{
  std::string name, src;
  uint64_t count = 0, minT = 0, maxT = 0, totT = 0, frames = 0;
};

struct Capture
{
  int64_t freq = 0;
  std::map<std::string, std::string> meta;
  std::string mainThread;
  std::vector<ThreadInfo> threads;           // global list
  std::unordered_map<int64_t, int> threadByTid;
  std::vector<Scope> scopes;
  std::unordered_map<std::string, uint32_t> scopeKey;
  std::vector<std::vector<Event>> events;     // per global thread
  std::vector<std::pair<uint64_t, uint64_t>> cpuFrames, gpuFrames;
  std::vector<float> summaryMs;
  std::map<std::string, UniqueEv> unique;
  int segments = 0;
  size_t rawBytes = 0;

  int thread_index(const ThreadInfo &t)
  {
    auto it = threadByTid.find(t.tid);
    if (it != threadByTid.end())
      return it->second;
    int idx = (int)threads.size();
    threads.push_back(t);
    threadByTid[t.tid] = idx;
    events.emplace_back();
    return idx;
  }

  uint32_t scope_index(const std::string &name, const std::string &src, int th, bool gpu, bool wait)
  {
    std::string key = name;
    key += '\x01';
    key += src;
    key += '\x01';
    key += std::to_string(th);
    key += gpu ? "G" : "C";
    auto it = scopeKey.find(key);
    if (it != scopeKey.end())
      return it->second;
    uint32_t idx = (uint32_t)scopes.size();
    Scope sc;
    sc.name = name;
    sc.src = src;
    sc.thread = th;
    sc.gpu = gpu;
    sc.wait = wait;
    scopes.push_back(sc);
    scopeKey.emplace(key, idx);
    return idx;
  }

  double ms(uint64_t ticks) const { return freq ? ticks * 1000.0 / (double)freq : 0.0; }
};

struct SegState
{
  std::vector<std::string> descName, descSrc;
  std::vector<bool> descWait;
  std::vector<ThreadInfo> threads; // as indexed by this segment's EventFrames
  std::vector<int> globalThread;
};

static std::vector<ThreadInfo> read_threads(Rd &r)
{
  int32_t cnt = r.i32();
  if (cnt < 0 || cnt > 100000)
    throw std::runtime_error("dap: bad thread count");
  std::vector<ThreadInfo> out;
  for (int i = 0; i < cnt; i++)
  {
    ThreadInfo t;
    t.tid = r.i64();
    r.i32(); // pid
    t.name = sanitize(r.sstr());
    r.i32(); // maxDepth
    r.i32(); // priority
    t.mask = r.i32();
    t.gpu = (t.mask & 2) || t.tid == -1;
    out.push_back(t);
  }
  return out;
}

static void parse_board(Rd &r, Capture &cap, SegState &st)
{
  r.i32(); // board
  int64_t freq = r.i64();
  r.i64(); // origin
  r.i32(); // precision
  r.i64();
  r.i64(); // time start/end
  auto th = read_threads(r);
  r.i32(); // fibers
  int32_t mainIdx = r.i32();
  for (;;)
  {
    uint8_t flags = r.u8();
    if (flags == 0xFF)
      break;
    std::string name = sanitize(r.sstr());
    std::string file = r.sstr();
    int32_t line = r.i32();
    r.vlq_u(); // color
    st.descName.push_back(name);
    st.descSrc.push_back(file.empty() ? std::string() : file + ":" + std::to_string(line));
    st.descWait.push_back(flags & 1);
  }
  r.i32();
  r.i32(); // mode, proc
  read_threads(r);
  r.i32();
  r.i32(); // pid, cores

  st.threads = th;
  st.globalThread.clear();
  for (auto &t : th)
    st.globalThread.push_back(cap.thread_index(t));
  if (!cap.freq)
  {
    cap.freq = freq;
    if (mainIdx >= 0 && mainIdx < (int)th.size())
      cap.mainThread = th[mainIdx].name;
  }
}

static void parse_summary(Rd &r, Capture &cap)
{
  r.i32();
  int32_t n = r.i32();
  if (n < 0 || n > 10000000)
    throw std::runtime_error("dap: bad summary");
  for (int i = 0; i < n; i++)
    cap.summaryMs.push_back(r.f32());
  std::string platform = r.sstr(), exe = r.sstr();
  std::map<std::string, std::string> kv;
  for (;;)
  {
    std::string k = r.sstr();
    if (k.empty())
      break;
    kv[k] = r.sstr();
  }
  if (!cap.meta.count("platform"))
  {
    cap.meta["platform"] = platform;
    cap.meta["executable"] = exe;
    for (auto &p : kv)
      cap.meta[sanitize(p.first)] = sanitize(p.second);
  }
}

static void parse_frames(Rd &r, Capture &cap)
{
  r.i32();
  for (;;)
  {
    int64_t typ = r.vlq_i();
    if (typ < 0)
      break;
    r.vlq_u();
    r.i64();
    auto &lst = typ == 0 ? cap.cpuFrames : cap.gpuFrames;
    for (;;)
    {
      uint64_t s = r.u64(), e = r.u64();
      if (s == U64_MARK && e == U64_MARK)
        break;
      lst.emplace_back(s, e);
    }
  }
}

static void parse_eventframe(Rd &r, Capture &cap, SegState &st)
{
  r.vlq_u();
  int64_t ti = r.vlq_i();
  r.vlq_i();
  r.vlq_i();
  int gth = -1;
  bool gpu = false;
  std::string tname = "?";
  if (ti >= 0 && ti < (int64_t)st.threads.size())
  {
    gth = st.globalThread[(size_t)ti];
    gpu = st.threads[(size_t)ti].gpu;
    tname = st.threads[(size_t)ti].name;
  }
  if (gth < 0)
  {
    ThreadInfo unk{"?", (int64_t)0x7FFFFFFF00000000ll, 0, false};
    gth = cap.thread_index(unk);
  }
  auto &ev = cap.events[gth];
  size_t first = ev.size();
  for (;;)
  {
    int64_t depth = r.vlq_i();
    if (depth < 0)
      break;
    uint64_t d = r.vlq_u();
    uint64_t s = (uint64_t)r.i64(), e = (uint64_t)r.i64();
    std::string nm = "?", src;
    bool wait = false;
    if (d < st.descName.size())
    {
      nm = st.descName[(size_t)d];
      src = st.descSrc[(size_t)d];
      wait = st.descWait[(size_t)d];
    }
    Event x;
    x.s = s;
    x.e = e < s ? s : e;
    x.scope = cap.scope_index(nm, src, gth, gpu, wait);
    x.depth = (uint16_t)std::min<int64_t>(depth, 65535);
    x.idle = 0;
    ev.push_back(x);
  }
  if (ev.size() - first == 1 && cap.scopes[ev[first].scope].name == tname)
    ev[first].idle = 1;
  r.i64();
  r.i64();
}

static void parse_unique(Rd &r, Capture &cap, SegState &st)
{
  r.i32();
  std::map<std::string, UniqueEv> seg;
  for (;;)
  {
    uint64_t occ = r.u64();
    if (occ == U64_MARK)
      break;
    uint64_t mn = r.u64(), mx = r.u64(), tot = r.u64();
    uint64_t d = r.vlq_u(), frames = r.vlq_u();
    std::string name = d < st.descName.size() ? st.descName[(size_t)d] : "?";
    auto &e = seg[name];
    if (e.name.empty())
    {
      e.name = name;
      e.minT = ~0ull;
    }
    if (e.src.empty() && d < st.descSrc.size())
      e.src = st.descSrc[(size_t)d];
    e.count += occ;
    e.totT += tot;
    e.frames = std::max(e.frames, frames);
    if (occ)
    {
      e.maxT = std::max(e.maxT, mx);
      e.minT = std::min(e.minT, mn);
    }
  }
  for (auto &p : seg) // counters are cumulative: keep the latest/largest snapshot
  {
    auto it = cap.unique.find(p.first);
    if (it == cap.unique.end() || p.second.count >= it->second.count)
      cap.unique[p.first] = p.second;
  }
}

static void parse_segment(const std::vector<uint8_t> &raw, Capture &cap)
{
  SegState st;
  size_t n = raw.size(), o = 0;
  while (o + 12 <= n)
  {
    uint32_t size;
    uint16_t typ, app;
    memcpy(&size, &raw[o + 4], 4);
    memcpy(&typ, &raw[o + 8], 2);
    memcpy(&app, &raw[o + 10], 2);
    size_t bs = o + 12;
    if (app != DAP_APP || size > n - bs)
      break;
    size_t be = bs + size;
    Rd r(raw.data(), bs, be);
    switch (typ)
    {
      case T_FrameDescBoard: parse_board(r, cap, st); break;
      case T_SummaryPack: parse_summary(r, cap); break;
      case T_FramesPack: parse_frames(r, cap); break;
      case T_EventFrame: parse_eventframe(r, cap, st); break;
      case T_UniqueEventsBoard: parse_unique(r, cap, st); break;
      case T_UniqueName: cap.meta["Unique name"] = sanitize(r.sstr()); break;
      default: break; // tags, callstacks, symbols, settings... not needed for the report
    }
    o = be;
  }
}

// ----------------------------------------------------------------------------
// 4) analysis + report
// ----------------------------------------------------------------------------

struct Options
{
  double spikeMs = -1; // auto
  int top = 25;
  int spikes = 15;
  double minMs = 0.5;
  bool raw = false;
  std::string out;
};

struct Stats
{
  size_t n = 0;
  double mn = 0, mx = 0, mean = 0, med = 0, p95 = 0, p99 = 0, p999 = 0;
};

static Stats stats(std::vector<double> v)
{
  Stats s;
  s.n = v.size();
  if (v.empty())
    return s;
  std::sort(v.begin(), v.end());
  auto pct = [&](double p) { return v[std::min(v.size() - 1, (size_t)(p * (v.size() - 1) + 0.5))]; };
  s.mn = v.front();
  s.mx = v.back();
  double sum = 0;
  for (double x : v)
    sum += x;
  s.mean = sum / v.size();
  s.med = pct(0.5);
  s.p95 = pct(0.95);
  s.p99 = pct(0.99);
  s.p999 = pct(0.999);
  return s;
}

struct FrameAgg
{
  uint64_t inclT = 0, selfT = 0;
  uint32_t calls = 0;
};

struct DapSummary
{
  size_t frames = 0, spikes = 0, events = 0;
  int segments = 0;
  bool spikeDump = false;
  double median = 0, p99 = 0, maxMs = 0, threshold = 0;
  std::string worstCause; // biggest self-time scope of the worst spike
  double worstMs = 0;
};

static std::string analyze(Capture &cap, const std::string &src, const Options &opt, DapSummary &sum)
{
  std::string R;
  auto line = [&](const std::string &s) { R += s; R += '\n'; };
  auto hdr = [&](const std::string &s) {
    R += '\n';
    line(s);
    line(std::string(s.size(), '='));
  };

  // ---- frames: sort + dedupe (spike dumps append overlapping segments)
  auto norm = [](std::vector<std::pair<uint64_t, uint64_t>> &v) {
    std::sort(v.begin(), v.end());
    v.erase(std::unique(v.begin(), v.end(), [](auto &a, auto &b) { return a.first == b.first; }), v.end());
  };
  norm(cap.cpuFrames);
  norm(cap.gpuFrames);

  // A ring dump can have several segments too, but each holds a long run of frames (256);
  // a spikes dump stores only a few frames per segment.
  sum.spikeDump = cap.segments > 1 && cap.cpuFrames.size() / (size_t)cap.segments < 64;

  // ---- events: dedupe, compute self time (per thread, via depth stack)
  size_t totalEvents = 0;
  for (auto &ev : cap.events)
  {
    std::sort(ev.begin(), ev.end(), [](const Event &a, const Event &b) {
      if (a.s != b.s) return a.s < b.s;
      if (a.depth != b.depth) return a.depth < b.depth;
      if (a.e != b.e) return a.e > b.e;
      return a.scope < b.scope;
    });
    ev.erase(std::unique(ev.begin(), ev.end(),
                         [](const Event &a, const Event &b) { return a.s == b.s && a.e == b.e && a.scope == b.scope && a.depth == b.depth; }),
             ev.end());
    totalEvents += ev.size();
  }
  std::vector<std::vector<uint64_t>> selfT(cap.events.size());
  for (size_t t = 0; t < cap.events.size(); t++)
  {
    auto &ev = cap.events[t];
    auto &sf = selfT[t];
    sf.resize(ev.size());
    std::vector<size_t> stack;
    for (size_t i = 0; i < ev.size(); i++)
    {
      sf[i] = ev[i].e - ev[i].s;
      while (!stack.empty() && (ev[stack.back()].e <= ev[i].s || ev[stack.back()].depth >= ev[i].depth))
        stack.pop_back();
      if (!stack.empty() && ev[stack.back()].depth + 1 == ev[i].depth && ev[i].e <= ev[stack.back()].e)
      {
        uint64_t d = ev[i].e - ev[i].s;
        auto &ps = sf[stack.back()];
        ps = ps > d ? ps - d : 0;
      }
      stack.push_back(i);
    }
    for (size_t i = 0; i < ev.size(); i++)
    {
      if (ev[i].idle)
        continue;
      auto &sc = cap.scopes[ev[i].scope];
      uint64_t d = ev[i].e - ev[i].s;
      sc.calls++;
      sc.inclTicks += d;
      sc.selfTicks += sf[i];
      sc.maxTicks = std::max(sc.maxTicks, d);
    }
  }

  // ---- header
  line("War Thunder daProfiler capture report");
  line(std::string(38, '='));
  line("Source file        : " + src);
  for (const char *k : {"executable", "platform", "CPU", "Dump time", "Time passed after launch", "Unique name"})
    if (cap.meta.count(k) && !cap.meta[k].empty())
      line(fmt("%-19s: %s", k, cap.meta[k].c_str()));
  std::string gpuName;
  for (auto &t : cap.threads)
    if (t.gpu && gpuName.empty())
      gpuName = t.name;
  if (!gpuName.empty())
    line("GPU                : " + gpuName);
  line(fmt("Segments           : %d (%s)", cap.segments, 
           sum.spikeDump ? "spike capture: several saved windows" : cap.segments > 1 ? "ring buffer, several dumps" : "single window (ring buffer)"));
  line(fmt("Decompressed size  : %.1f MB", cap.rawBytes / 1048576.0));
  line(fmt("Timer frequency    : %lld Hz", (long long)cap.freq));
  line(fmt("Threads / scopes   : %zu / %zu, events: %zu", cap.threads.size(), cap.scopes.size(), totalEvents));
  if (!cap.mainThread.empty())
    line("Main thread        : " + cap.mainThread);

  // ---- frame time stats
  std::vector<double> fms;
  for (auto &f : cap.cpuFrames)
    fms.push_back(cap.ms(f.second - f.first));
  // GPU time per CPU frame = depth-0 GPU events bucketed by start
  std::vector<double> gpuPerFrame(cap.cpuFrames.size(), 0.0);

  auto frameOf = [&](uint64_t tick) -> long {
    auto it = std::upper_bound(cap.cpuFrames.begin(), cap.cpuFrames.end(), std::make_pair(tick, U64_MARK));
    if (it == cap.cpuFrames.begin())
      return -1;
    --it;
    if (tick >= it->second)
      return -1;
    return (long)(it - cap.cpuFrames.begin());
  };
  for (size_t t = 0; t < cap.events.size(); t++)
    if (cap.threads[t].gpu)
      for (auto &e : cap.events[t])
        if (e.depth == 0 && !e.idle)
        {
          long f = frameOf(e.s);
          if (f >= 0)
            gpuPerFrame[(size_t)f] += cap.ms(e.e - e.s);
        }

  hdr("Frame times (CPU frames)");
  Stats fs = stats(fms);
  if (!fs.n && !cap.summaryMs.empty())
  {
    for (float x : cap.summaryMs)
      fms.push_back(x);
    fs = stats(fms);
    line("(no frame boundaries in dump, using summary frame list)");
  }
  if (fs.n)
  {
    line(fmt("Frames : %zu", fs.n));
    if (sum.spikeDump)
      line("NOTE: a spikes dump stores only short windows around hitches, so mean/percentiles\n"
           "      are biased towards slow frames. Use the ring dump for typical performance.");
    line(fmt("min %.2f | median %.2f | mean %.2f | p95 %.2f | p99 %.2f | p99.9 %.2f | max %.2f  [ms]", fs.mn, fs.med, fs.mean, fs.p95,
             fs.p99, fs.p999, fs.mx));
    line(fmt("FPS    : median %.0f, mean %.0f, 1%% low %.0f", 1000.0 / fs.med, 1000.0 / fs.mean, 1000.0 / fs.p99));
    struct B { double lim; const char *lab; } bk[] = {{8.34, "< 8.3 ms (>120 fps)"}, {16.67, "8.3-16.7 ms (60-120)"},
      {33.34, "16.7-33.3 ms (30-60)"}, {50, "33-50 ms"}, {100, "50-100 ms"}, {1e18, ">= 100 ms (freeze)"}};
    size_t cnt[6] = {0};
    for (double x : fms)
      for (int i = 0; i < 6; i++)
        if (x < bk[i].lim) { cnt[i]++; break; }
    line("Distribution:");
    for (int i = 0; i < 6; i++)
    {
      double p = 100.0 * cnt[i] / fs.n;
      line(fmt("  %-22s %7zu  %6.2f%%  %s", bk[i].lab, cnt[i], p, std::string((size_t)std::lround(p / 2.5), '#').c_str()));
    }
    std::vector<double> g;
    for (double x : gpuPerFrame)
      if (x > 0) g.push_back(x);
    Stats gs = stats(g);
    if (gs.n)
      line(fmt("GPU busy per frame: median %.2f | p99 %.2f | max %.2f ms  (%s)", gs.med, gs.p99, gs.mx,
               gs.med > fs.med * 0.9 ? "GPU-bound most of the time" : "CPU-bound / GPU has headroom"));
  }
  else
    line("No frames found.");
  if (!cap.summaryMs.empty() && cap.summaryMs.size() != fms.size())
  {
    std::string s = "Summary frame list (from the dump header): ";
    for (size_t i = 0; i < cap.summaryMs.size() && i < 32; i++)
      s += fmt("%s%.1f", i ? ", " : "", cap.summaryMs[i]);
    if (cap.summaryMs.size() > 32) s += ", ...";
    line(s + " ms");
  }

  // ---- spike frames
  double thr = opt.spikeMs > 0 ? opt.spikeMs : std::max(2.0 * fs.med, 25.0);
  std::vector<size_t> spk;
  for (size_t i = 0; i < cap.cpuFrames.size(); i++)
    if (fms[i] >= thr) spk.push_back(i);
  std::sort(spk.begin(), spk.end(), [&](size_t a, size_t b) { return fms[a] > fms[b]; });

  sum.frames = fs.n;
  sum.median = fs.med;
  sum.p99 = fs.p99;
  sum.maxMs = fs.mx;
  sum.threshold = thr;
  sum.spikes = spk.size();
  sum.segments = cap.segments;
  sum.events = totalEvents;
  hdr(fmt("Spike frames (>= %.1f ms): %zu", thr, spk.size()));
  if (!spk.empty())
  {
    // bucket events into frames once, but only for spike frames
    std::vector<int> isSpike(cap.cpuFrames.size(), -1);
    size_t nShow = std::min(spk.size(), (size_t)std::max(0, opt.spikes));
    for (size_t k = 0; k < nShow; k++) isSpike[spk[k]] = (int)k;
    std::vector<std::unordered_map<uint32_t, FrameAgg>> agg(nShow);
    std::vector<std::vector<std::pair<size_t, size_t>>> mainEv(nShow); // (thread, idx)
    int mainTh = -1;
    for (size_t t = 0; t < cap.threads.size(); t++)
      if (cap.threads[t].name == cap.mainThread) { mainTh = (int)t; break; }
    for (size_t t = 0; t < cap.events.size(); t++)
      for (size_t i = 0; i < cap.events[t].size(); i++)
      {
        auto &e = cap.events[t][i];
        if (e.idle) continue;
        long f = frameOf(e.s);
        if (f < 0 || isSpike[(size_t)f] < 0) continue;
        int k = isSpike[(size_t)f];
        auto &a = agg[(size_t)k][e.scope];
        a.inclT += e.e - e.s;
        a.selfT += selfT[t][i];
        a.calls++;
        if ((int)t == mainTh && e.depth <= 3 && cap.ms(e.e - e.s) >= std::max(opt.minMs, 1.0))
          mainEv[(size_t)k].push_back({t, i});
      }

    if (nShow)
    {
      uint32_t best = 0; uint64_t bt = 0; bool any = false;
      for (auto &p : agg[0])
        if (!cap.scopes[p.first].gpu && p.second.selfT > bt) { bt = p.second.selfT; best = p.first; any = true; }
      sum.worstMs = fms[spk[0]];
      if (any)
        sum.worstCause = fmt("%s (%.1f ms, thread %s)", cap.scopes[best].name.c_str(), cap.ms(bt), cap.threads[cap.scopes[best].thread].name.c_str());
    }
    // overview table
    line(fmt("%-4s %-8s %-10s %-10s %s", "#", "frame", "CPU ms", "GPU ms", "biggest self-time scope (thread)"));
    for (size_t k = 0; k < nShow; k++)
    {
      size_t f = spk[k];
      uint32_t best = 0; uint64_t bt = 0; bool any = false;
      for (auto &p : agg[k])
        if (!cap.scopes[p.first].gpu && p.second.selfT > bt) { bt = p.second.selfT; best = p.first; any = true; }
      std::string desc = any ? fmt("%s  %.1f ms  (%s)", ellipsize(cap.scopes[best].name, 48).c_str(), cap.ms(bt),
                                   cap.threads[cap.scopes[best].thread].name.c_str()) : "-";
      line(fmt("%-4zu %-8zu %-10.2f %-10.2f %s", k + 1, f, fms[f], gpuPerFrame[f], desc.c_str()));
    }
    if (spk.size() > nShow)
      line(fmt("... %zu more spike frames not detailed (raise the \"Stutters to detail\" limit)", spk.size() - nShow));

    for (size_t k = 0; k < nShow; k++)
    {
      size_t f = spk[k];
      R += '\n';
      line(fmt("--- Spike #%zu: frame %zu, %.2f ms (CPU), GPU %.2f ms, at +%.3f s after the first saved frame ---", k + 1, f, fms[f],
               gpuPerFrame[f], cap.ms(cap.cpuFrames[f].first - cap.cpuFrames.front().first) / 1000.0));
      // main thread timeline
      if (!mainEv[k].empty())
      {
        line(fmt("Main thread (%s) timeline, scopes >= %.1f ms, depth <= 3:", cap.mainThread.c_str(), std::max(opt.minMs, 1.0)));
        auto &mv = mainEv[k];
        std::sort(mv.begin(), mv.end(), [&](auto &a, auto &b) {
          auto &ea = cap.events[a.first][a.second], &eb = cap.events[b.first][b.second];
          return ea.s != eb.s ? ea.s < eb.s : ea.depth < eb.depth;
        });
        size_t shown = 0;
        for (auto &p : mv)
        {
          if (shown++ >= 40) { line("    ..."); break; }
          auto &e = cap.events[p.first][p.second];
          auto &sc = cap.scopes[e.scope];
          line(fmt("  %+8.2f ms %s%-*s %8.2f ms (self %.2f)%s", cap.ms(e.s - cap.cpuFrames[f].first), std::string(e.depth * 2, ' ').c_str(),
                   std::max(1, 50 - e.depth * 2), ellipsize(sc.name, 50 - e.depth * 2).c_str(), cap.ms(e.e - e.s),
                   cap.ms(selfT[p.first][p.second]), sc.wait ? "  [WAIT]" : ""));
        }
      }
      // top self time, all threads
      std::vector<std::pair<uint32_t, FrameAgg>> v(agg[k].begin(), agg[k].end());
      std::sort(v.begin(), v.end(), [](auto &a, auto &b) { return a.second.selfT > b.second.selfT; });
      line("Top self time in this frame (all threads):");
      line(fmt("  %-50s %-22s %9s %9s %6s", "scope", "thread", "self ms", "incl ms", "calls"));
      int shown = 0;
      for (auto &p : v)
      {
        if (shown >= 12) break;
        double sm = cap.ms(p.second.selfT);
        if (sm < opt.minMs) break;
        auto &sc = cap.scopes[p.first];
        line(fmt("  %-50s %-22s %9.2f %9.2f %6u%s%s", ellipsize(sc.name, 50).c_str(),
                 ellipsize(cap.threads[sc.thread].name, 22).c_str(), sm, cap.ms(p.second.inclT), p.second.calls,
                 sc.wait ? " [WAIT]" : "", sc.gpu ? " [GPU]" : ""));
        shown++;
      }
      if (!shown) line("  (nothing above the threshold)");
    }
  }

  // ---- whole-capture tops
  auto topTable = [&](const char *title, bool bySelf, bool mainOnly) {
    std::vector<uint32_t> idx;
    for (uint32_t i = 0; i < cap.scopes.size(); i++)
    {
      auto &sc = cap.scopes[i];
      if (!sc.calls) continue;
      if (mainOnly && cap.threads[sc.thread].name != cap.mainThread) continue;
      idx.push_back(i);
    }
    std::sort(idx.begin(), idx.end(), [&](uint32_t a, uint32_t b) {
      return bySelf ? cap.scopes[a].selfTicks > cap.scopes[b].selfTicks : cap.scopes[a].inclTicks > cap.scopes[b].inclTicks;
    });
    hdr(title);
    double nf = fs.n ? (double)fs.n : 1.0;
    line(fmt("%-50s %-22s %8s %10s %10s %9s %9s", "scope", "thread", "calls", "incl ms", "self ms", "per frame", "max ms"));
    for (int k = 0; k < opt.top && k < (int)idx.size(); k++)
    {
      auto &sc = cap.scopes[idx[k]];
      double tot = cap.ms(bySelf ? sc.selfTicks : sc.inclTicks);
      line(fmt("%-50s %-22s %8llu %10.1f %10.1f %9.3f %9.2f%s%s", ellipsize(sc.name, 50).c_str(),
               ellipsize(cap.threads[sc.thread].name, 22).c_str(), (unsigned long long)sc.calls, cap.ms(sc.inclTicks),
               cap.ms(sc.selfTicks), tot / nf, cap.ms(sc.maxTicks), sc.wait ? " [WAIT]" : "", sc.gpu ? " [GPU]" : ""));
    }
  };
  topTable("Main thread: top scopes by inclusive time (whole capture)", false, true);
  topTable("All threads: top scopes by self time (whole capture)", true, false);

  // single longest occurrences (often the direct cause of a hitch)
  {
    hdr("Longest single scope occurrences by self time (CPU, excluding waits)");
    struct L { uint64_t d; size_t t, i; };
    std::vector<L> v;
    for (size_t t = 0; t < cap.events.size(); t++)
      for (size_t i = 0; i < cap.events[t].size(); i++)
      {
        auto &e = cap.events[t][i];
        auto &sc = cap.scopes[e.scope];
        if (e.idle || sc.gpu || sc.wait || e.depth == 0) continue;
        v.push_back({selfT[t][i], t, i});
      }
    size_t n = std::min(v.size(), (size_t)opt.top);
    std::partial_sort(v.begin(), v.begin() + n, v.end(), [](const L &a, const L &b) { return a.d > b.d; });
    line(fmt("%-50s %-22s %9s %9s %7s", "scope", "thread", "ms", "self ms", "frame"));
    for (size_t k = 0; k < n; k++)
    {
      auto &e = cap.events[v[k].t][v[k].i];
      auto &sc = cap.scopes[e.scope];
      long f = frameOf(e.s);
      line(fmt("%-50s %-22s %9.2f %9.2f %7s", ellipsize(sc.name, 50).c_str(), ellipsize(cap.threads[v[k].t].name, 22).c_str(),
               cap.ms(e.e - e.s), cap.ms(v[k].d), f >= 0 ? std::to_string(f).c_str() : "-"));
    }
  }

  // ---- unique events
  if (!cap.unique.empty())
  {
    std::vector<const UniqueEv *> u;
    for (auto &p : cap.unique)
      if (p.second.count) u.push_back(&p.second);
    std::sort(u.begin(), u.end(), [](auto a, auto b) { return a->totT > b->totT; });
    hdr("Rare events since game start (cumulative, DA_PROFILE_UNIQUE_EVENT)");
    line(fmt("%-60s %10s %11s %10s %10s", "event", "count", "total ms", "avg ms", "max ms"));
    for (int k = 0; k < opt.top && k < (int)u.size(); k++)
      line(fmt("%-60s %10llu %11.1f %10.3f %10.2f", ellipsize(u[k]->name, 60).c_str(), (unsigned long long)u[k]->count, cap.ms(u[k]->totT),
               cap.ms(u[k]->totT) / (double)u[k]->count, cap.ms(u[k]->maxT)));
  }

  hdr("Threads");
  for (size_t t = 0; t < cap.threads.size(); t++)
  {
    uint64_t busy = 0;
    size_t n = 0;
    for (auto &e : cap.events[t])
      if (e.depth == 0 && !e.idle) { busy += e.e - e.s; n++; }
    if (!n) continue;
    line(fmt("%-40s tid %-8lld top-level busy %10.1f ms%s", ellipsize(cap.threads[t].name, 40).c_str(), (long long)cap.threads[t].tid,
             cap.ms(busy), cap.threads[t].gpu ? "  [GPU]" : ""));
  }
  line("\nLegend: incl = time including nested scopes, self = time excluding nested scopes,");
  line("[WAIT] = lock/sleep/wait scope (thread was blocked, not working).");
  return R;
}


// ----------------------------------------------------------------------------
// .dap loading with progress messages
// ----------------------------------------------------------------------------

static bool load_dap(const std::wstring &path, Capture &cap)
{
  std::vector<uint8_t> file;
  std::wstring err;
  if (!read_file(path, file, err))
  {
    LOG(L_ERR, T(S_READFAIL), err.c_str());
    return false;
  }
  LOG(L_INFO, T(S_DAP_LOADED), file.size() / 1048576.0);
  size_t pos = 0;
  int lastReported = 0;
  while (pos + 8 <= file.size())
  {
    uint32_t magic;
    uint16_t ver, flags;
    memcpy(&magic, &file[pos], 4);
    memcpy(&ver, &file[pos + 4], 2);
    memcpy(&flags, &file[pos + 6], 2);
    (void)ver;
    if (magic != DAP_MAGIC)
    {
      if (cap.segments == 0)
      {
        LOG(L_ERR, T(S_DAP_NOTDAP));
        return false;
      }
      LOG(L_WARN, T(S_DAP_TRAILING), cap.segments, file.size() - pos);
      break;
    }
    std::vector<uint8_t> raw;
    size_t used;
    bool stop = false;
    if (flags & DAP_FLAG_ZLIB)
    {
      Inflater inf(file.data() + pos + 8, file.size() - pos - 8, raw);
      try
      {
        used = inf.run_zlib();
      }
      catch (const std::exception &ex)
      {
        LOG(L_WARN, T(S_DAP_SEGBROKEN), cap.segments + 1, to_w(ex.what()).c_str());
        if (raw.empty())
          return cap.segments > 0;
        used = file.size() - pos - 8;
        stop = true;
      }
    }
    else if (flags == 0)
    {
      raw.assign(file.begin() + pos + 8, file.end());
      used = raw.size();
    }
    else
    {
      LOG(L_WARN, T(S_DAP_SEGFLAGS), (unsigned)flags);
      break;
    }
    cap.segments++;
    cap.rawBytes += raw.size();
    try
    {
      parse_segment(raw, cap);
    }
    catch (const std::exception &ex)
    {
      LOG(L_WARN, T(S_DAP_SEGPARTIAL), cap.segments, to_w(ex.what()).c_str());
    }
    if (cap.segments - lastReported >= 25)
    {
      LOG(L_DETAIL, T(S_DAP_PROGRESS), cap.segments);
      lastReported = cap.segments;
    }
    pos += 8 + used;
    if (stop)
      break;
  }
  LOG(L_INFO, T(S_DAP_DONE), cap.segments, cap.rawBytes / 1048576.0);
  return cap.segments > 0;
}

// ----------------------------------------------------------------------------
// jobs
// ----------------------------------------------------------------------------

enum JobMode
{
  MODE_AUTO = 0,
  MODE_CLOG,
  MODE_DAP
};

struct Job
{
  std::vector<std::wstring> files;
  int mode = MODE_AUTO;
  Options opt;
  std::wstring outDir; // empty = next to the source file
  bool openReport = false;
};

struct DoneInfo
{
  int ok = 0, failed = 0;
  std::wstring lastOutput;
  bool lastIsDap = false;
  std::wstring reportToOpen;
};

static bool has_dap_magic(const std::wstring &path)
{
  FILE *f = _wfopen(path.c_str(), L"rb");
  if (!f)
    return false;
  uint8_t h[4] = {0};
  size_t n = fread(h, 1, 4, f);
  fclose(f);
  uint32_t m;
  memcpy(&m, h, 4);
  return n == 4 && m == DAP_MAGIC;
}

static double text_ratio(const uint8_t *p, size_t n)
{
  n = std::min<size_t>(n, 65536);
  if (!n)
    return 1.0;
  size_t good = 0;
  for (size_t i = 0; i < n; i++)
  {
    uint8_t c = p[i];
    if (c == '\n' || c == '\r' || c == '\t' || (c >= 32 && c != 127))
      good++;
  }
  return (double)good / (double)n;
}

static std::wstring out_path(const std::wstring &in, const wchar_t *suffix, const std::wstring &outDir)
{
  if (outDir.empty())
    return in + suffix;
  size_t slash = in.find_last_of(L"\\/");
  std::wstring dir = outDir;
  if (dir.back() != L'\\' && dir.back() != L'/')
    dir += L'\\';
  return dir + (slash == std::wstring::npos ? in : in.substr(slash + 1)) + suffix;
}

static bool do_clog(const std::wstring &in, const std::wstring &out)
{
  LOG(L_INFO, T(S_CLOG_START));
  std::vector<uint8_t> d;
  std::wstring err;
  if (!read_file(in, d, err))
  {
    LOG(L_ERR, T(S_READFAIL), err.c_str());
    return false;
  }
  if (d.empty())
    LOG(L_WARN, T(S_CLOG_EMPTY));
  double before = text_ratio(d.data(), d.size());
  for (size_t i = 0; i < d.size(); i++)
    d[i] ^= CLOG_KEY[i & 127];
  double after = text_ratio(d.data(), d.size());
  bool existed = file_exists(out);
  if (!write_file(out, d.data(), d.size(), err))
  {
    LOG(L_ERR, T(S_WRITEFAIL), out.c_str(), err.c_str());
    LOG(L_DETAIL, T(S_WRITE_HINT));
    return false;
  }
  LOG(L_OK, T(S_CLOG_SAVED), out.c_str(), d.size() / 1024.0, existed ? T(S_OVERWRITTEN) : L"");
  // bytes >= 128 count as text (UTF-8), so even random data scores about 0.88; real logs score 1.0
  if (!d.empty() && after < 0.97)
  {
    if (before > 0.95)
      LOG(L_WARN, T(S_CLOG_ALREADY));
    else
      LOG(L_WARN, T(S_CLOG_NOTTEXT));
  }
  return true;
}

static bool do_dap(const std::wstring &in, const std::wstring &out, const Options &opt)
{
  Capture cap;
  if (!load_dap(in, cap))
    return false;
  size_t nev = 0;
  for (auto &e : cap.events)
    nev += e.size();
  LOG(L_INFO, T(S_DAP_ANALYZE), nev, cap.threads.size(), cap.scopes.size());
  DapSummary sum;
  std::string rep = analyze(cap, to_u8(in), opt, sum);
  std::wstring err;
  bool existed = file_exists(out);
  if (!write_file(out, rep.data(), rep.size(), err))
  {
    LOG(L_ERR, T(S_REPORT_WRITEFAIL), out.c_str(), err.c_str());
    LOG(L_DETAIL, T(S_WRITE_HINT));
    return false;
  }
  LOG(L_OK, T(S_REPORT_SAVED), out.c_str(), existed ? T(S_OVERWRITTEN) : L"");
  if (cap.meta.count("Dump time"))
    LOG(L_DETAIL, T(S_DUMP_TIME), to_w(cap.meta["Dump time"]).c_str(),
        to_w(cap.meta.count("Time passed after launch") ? cap.meta["Time passed after launch"] : std::string("?")).c_str());
  if (sum.frames)
  {
    LOG(L_DETAIL, T(S_FRAMES), sum.frames, sum.median,
        sum.median > 0 ? 1000.0 / sum.median : 0.0, sum.p99, sum.maxMs);
    LOG(sum.spikes ? L_WARN : L_DETAIL, T(S_SPIKES), sum.threshold, sum.spikes);
    if (!sum.worstCause.empty())
      LOG(L_DETAIL, T(S_WORST), sum.worstMs, to_w(sum.worstCause).c_str());
    if (sum.spikeDump)
      LOG(L_DETAIL, T(S_SPIKES_NOTE), sum.segments);
  }
  else
    LOG(L_WARN, T(S_NO_FRAMES));
  return true;
}

static void run_job(Job job)
{
  DoneInfo *done = new DoneInfo();
  auto t0 = std::chrono::steady_clock::now();
  for (size_t i = 0; i < job.files.size(); i++)
  {
    const std::wstring &f = job.files[i];
    auto ts = std::chrono::steady_clock::now();
    LOG(L_INFO, T(S_FILE), i + 1, job.files.size(), f.c_str());
    bool ok = false;
    try
    {
      if (!file_exists(f))
      {
        LOG(L_ERR, T(S_NOT_EXIST));
      }
      else
      {
        bool dap = has_dap_magic(f);
        int mode = job.mode == MODE_AUTO ? (dap ? MODE_DAP : MODE_CLOG) : job.mode;
        if (mode == MODE_CLOG && dap)
          LOG(L_ERR, T(S_IS_DAP));
        else if (mode == MODE_DAP && !dap)
          LOG(L_ERR, T(S_NOT_DAP));
        else if (mode == MODE_CLOG)
        {
          std::wstring out = out_path(f, L".txt", job.outDir);
          ok = do_clog(f, out);
          if (ok)
          {
            done->lastOutput = out;
            done->lastIsDap = false;
          }
        }
        else
        {
          std::wstring out = out_path(f, L".report.txt", job.outDir);
          ok = do_dap(f, out, job.opt);
          if (ok)
          {
            done->lastOutput = out;
            done->lastIsDap = true;
            if (job.openReport)
              done->reportToOpen = out;
          }
        }
      }
    }
    catch (const std::bad_alloc &)
    {
      LOG(L_ERR, T(S_NOMEM_FILE));
    }
    catch (const std::exception &ex)
    {
      LOG(L_ERR, T(S_UNEXPECTED), to_w(ex.what()).c_str());
    }
    double sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - ts).count();
    LOG(L_DETAIL, T(S_TIME), sec);
    (ok ? done->ok : done->failed)++;
  }
  double sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  if (done->failed)
    LOG(L_ERR, T(S_DONE_ERR), done->ok, done->failed, sec);
  else
    LOG(L_OK, T(S_DONE_OK), done->ok, sec);
  if (!g_main || !PostMessageW(g_main, WM_APP_DONE, 0, (LPARAM)done))
    delete done;
}

// ----------------------------------------------------------------------------
// GUI
// ----------------------------------------------------------------------------

enum
{
  IDC_CLOG = 101,
  IDC_DAP,
  IDC_SHOW,
  IDC_CLEAR,
  IDC_OUTDIR,
  IDC_PICKDIR,
  IDC_RESETDIR,
  IDC_SPIKEMS,
  IDC_SPIKES,
  IDC_OPENAFTER,
  IDC_LOG,
  IDC_LBL_DIR,
  IDC_LBL_SPIKEMS,
  IDC_LBL_SPIKES,
  IDC_LBL_LANG,
  IDC_LANG,
  IDC_LBL_THEME,
  IDC_THEME,
  IDC_AI,
};

static const int IDI_APPICON = 101; // icon id in WTDecrypter.rc
static HINSTANCE g_inst;
static HWND g_ctl[32];
static HWND g_log;
static bool g_rich = false;
static HFONT g_fontUi, g_fontMono;
static int g_dpi = 96;
static std::atomic<bool> g_busy{false};
static std::wstring g_outDir;      // last chosen output folder (remembered while g_nextToFile is on)
static bool g_nextToFile = true;   // "Next to file" toggle
static std::wstring g_lastOutput;
static bool g_lastIsDap = false;

static int S(int v) { return MulDiv(v, g_dpi, 96); }
static HWND C(int id) { return g_ctl[id - 100]; }

// ---- theme (light / dark / as in Windows) ----
enum { THEME_LIGHT = 0, THEME_DARK, THEME_SYSTEM }; // order of the combo box; stored in the registry
static int g_theme = THEME_SYSTEM;
static bool g_dark = false; // the theme actually in use
static const COLORREF DARK_BACK = RGB(32, 32, 32), DARK_EDIT = RGB(45, 45, 45), DARK_LOG = RGB(24, 24, 24), DARK_TEXT = RGB(235, 235, 235);
static HBRUSH g_brBack, g_brEdit;

static COLORREF LogColor(int lvl)
{
  switch (lvl)
  {
    case L_OK: return g_dark ? RGB(95, 205, 115) : RGB(0, 125, 40);
    case L_WARN: return g_dark ? RGB(240, 175, 75) : RGB(190, 105, 0);
    case L_ERR: return g_dark ? RGB(255, 110, 110) : RGB(200, 0, 0);
    case L_DETAIL: return g_dark ? RGB(150, 170, 240) : RGB(60, 70, 140);
    default: return g_dark ? RGB(220, 220, 220) : RGB(35, 35, 35);
  }
}

static std::vector<std::pair<int, std::wstring>> g_logLines; // kept to repaint the log after a theme change

static void WriteLogLine(int lvl, const std::wstring &line)
{
  if (g_rich)
  {
    GETTEXTLENGTHEX gl = {GTL_NUMCHARS | GTL_PRECISE, 1200};
    LONG len = (LONG)SendMessageW(g_log, EM_GETTEXTLENGTHEX, (WPARAM)&gl, 0);
    CHARRANGE cr = {len, len};
    SendMessageW(g_log, EM_EXSETSEL, 0, (LPARAM)&cr);
    CHARFORMAT2W cf = {};
    cf.cbSize = sizeof(cf);
    cf.dwMask = CFM_COLOR | CFM_BOLD;
    cf.crTextColor = LogColor(lvl);
    cf.dwEffects = (lvl == L_OK || lvl == L_ERR) ? CFE_BOLD : 0;
    SendMessageW(g_log, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&cf);
    SendMessageW(g_log, EM_REPLACESEL, FALSE, (LPARAM)line.c_str());
  }
  else
  {
    int len = GetWindowTextLengthW(g_log);
    SendMessageW(g_log, EM_SETSEL, len, len);
    SendMessageW(g_log, EM_REPLACESEL, FALSE, (LPARAM)line.c_str());
  }
  SendMessageW(g_log, WM_VSCROLL, SB_BOTTOM, 0);
}

static void AppendLog(int lvl, const std::wstring &msg)
{
  SYSTEMTIME st;
  GetLocalTime(&st);
  size_t w = 0;
  for (int id : {S_TAG_INFO, S_TAG_OK, S_TAG_WARN, S_TAG_ERR})
    w = std::max(w, wcslen(T(id)));
  std::wstring tag = lvl == L_OK ? T(S_TAG_OK) : lvl == L_WARN ? T(S_TAG_WARN) : lvl == L_ERR ? T(S_TAG_ERR) : lvl == L_DETAIL ? L"" : T(S_TAG_INFO);
  tag.resize(w, L' ');
  wchar_t pre[96];
  swprintf(pre, 96, L"[%02d:%02d:%02d] %ls  ", st.wHour, st.wMinute, st.wSecond, tag.c_str());
  g_logLines.emplace_back(lvl, std::wstring(pre) + msg + L"\r\n");
  WriteLogLine(lvl, g_logLines.back().second);
}

static void SetBusy(bool busy)
{
  g_busy = busy;
  for (int id : {IDC_CLOG, IDC_DAP, IDC_PICKDIR, IDC_RESETDIR, IDC_SPIKEMS, IDC_SPIKES, IDC_OPENAFTER})
    EnableWindow(C(id), !busy);
  SetWindowTextW(g_main, busy ? T(S_TITLE_BUSY) : T(S_TITLE));
}

static void UpdateOutDirText()
{
  SetWindowTextW(C(IDC_OUTDIR), g_nextToFile ? T(S_OUTDIR_NEXT) : g_outDir.empty() ? T(S_OUTDIR_ASK) : g_outDir.c_str());
  SendMessageW(C(IDC_RESETDIR), BM_SETCHECK, g_nextToFile ? BST_CHECKED : BST_UNCHECKED, 0);
  InvalidateRect(C(IDC_RESETDIR), nullptr, TRUE);
}

// The "Next to file" button is filled with a darker shade while the option is on.
static LRESULT DrawToggle(const NMCUSTOMDRAW *cd)
{
  if (cd->dwDrawStage != CDDS_PREPAINT || !g_nextToFile)
    return CDRF_DODEFAULT;
  bool disabled = (cd->uItemState & CDIS_DISABLED) != 0;
  bool hot = (cd->uItemState & (CDIS_HOT | CDIS_SELECTED)) != 0;
  RECT rc = cd->rc;
  FillRect(cd->hdc, &rc, g_dark ? g_brBack : GetSysColorBrush(COLOR_BTNFACE));
  HBRUSH br = CreateSolidBrush(g_dark ? (hot && !disabled ? RGB(28, 28, 28) : RGB(12, 12, 12)) : disabled ? RGB(200, 200, 200) : hot ? RGB(150, 150, 150) : RGB(168, 168, 168));
  HPEN pen = CreatePen(PS_SOLID, 1, g_dark ? (disabled ? RGB(70, 70, 70) : RGB(150, 150, 150)) : disabled ? RGB(180, 180, 180) : RGB(105, 105, 105));
  HGDIOBJ oldBr = SelectObject(cd->hdc, br), oldPen = SelectObject(cd->hdc, pen), oldFont = SelectObject(cd->hdc, g_fontUi);
  RoundRect(cd->hdc, rc.left + 1, rc.top + 1, rc.right - 1, rc.bottom - 1, S(6), S(6));
  SetBkMode(cd->hdc, TRANSPARENT);
  SetTextColor(cd->hdc, disabled ? RGB(120, 120, 120) : g_dark ? DARK_TEXT : RGB(0, 0, 0));
  wchar_t text[128];
  int n = GetWindowTextW(cd->hdr.hwndFrom, text, 128);
  DrawTextW(cd->hdc, text, n, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
  if (cd->uItemState & CDIS_FOCUS)
  {
    InflateRect(&rc, -S(4), -S(4));
    DrawFocusRect(cd->hdc, &rc);
  }
  SelectObject(cd->hdc, oldFont);
  SelectObject(cd->hdc, oldPen);
  SelectObject(cd->hdc, oldBr);
  DeleteObject(pen);
  DeleteObject(br);
  return CDRF_SKIPDEFAULT;
}

// The system draws check box captions in black even in dark mode, so draw the whole control.
static LRESULT DrawDarkCheck(const NMCUSTOMDRAW *cd)
{
  if (cd->dwDrawStage != CDDS_PREPAINT || !g_dark)
    return CDRF_DODEFAULT;
  HWND h = cd->hdr.hwndFrom;
  HTHEME th = OpenThemeData(h, L"Button");
  if (!th)
    return CDRF_DODEFAULT;
  bool disabled = (cd->uItemState & CDIS_DISABLED) != 0;
  int state = disabled ? 4 : (cd->uItemState & CDIS_SELECTED) ? 3 : (cd->uItemState & CDIS_HOT) ? 2 : 1; // CBS_UNCHECKED*
  if (SendMessageW(h, BM_GETCHECK, 0, 0) == BST_CHECKED)
    state += 4; // CBS_CHECKED*
  const int BP_CHECK = 3;
  RECT rc = cd->rc;
  FillRect(cd->hdc, &rc, g_brBack);
  SIZE sz = {S(13), S(13)};
  GetThemePartSize(th, cd->hdc, BP_CHECK, state, nullptr, TS_DRAW, &sz);
  RECT box = {rc.left, rc.top + (rc.bottom - rc.top - sz.cy) / 2, rc.left + sz.cx, 0};
  box.bottom = box.top + sz.cy;
  DrawThemeBackground(th, cd->hdc, BP_CHECK, state, &box, nullptr);
  CloseThemeData(th);
  wchar_t text[256];
  int n = GetWindowTextW(h, text, 256);
  HGDIOBJ oldFont = SelectObject(cd->hdc, g_fontUi);
  SetBkMode(cd->hdc, TRANSPARENT);
  SetTextColor(cd->hdc, disabled ? RGB(120, 120, 120) : DARK_TEXT);
  rc.left = box.right + S(4);
  DrawTextW(cd->hdc, text, n, &rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
  if (cd->uItemState & CDIS_FOCUS)
  {
    DrawTextW(cd->hdc, text, n, &rc, DT_LEFT | DT_SINGLELINE | DT_NOPREFIX | DT_CALCRECT);
    OffsetRect(&rc, 0, (cd->rc.bottom - cd->rc.top - (rc.bottom - rc.top)) / 2);
    DrawFocusRect(cd->hdc, &rc);
  }
  SelectObject(cd->hdc, oldFont);
  return CDRF_SKIPDEFAULT;
}

static bool PickFolder(HWND owner, std::wstring &out);

static void StartJob(std::vector<std::wstring> files, int mode)
{
  if (files.empty())
    return;
  if (g_busy)
  {
    LOG(L_WARN, T(S_BUSY_WAIT));
    return;
  }
  if (!g_nextToFile && g_outDir.empty()) // no target folder chosen yet: ask now
  {
    if (!PickFolder(g_main, g_outDir))
      return;
    UpdateOutDirText();
    AppendLog(L_INFO, T(S_OUTDIR_SET) + g_outDir);
  }
  Job job;
  job.files = std::move(files);
  job.mode = mode;
  job.outDir = g_nextToFile ? std::wstring() : g_outDir;
  wchar_t buf[64];
  GetWindowTextW(C(IDC_SPIKEMS), buf, 64);
  for (wchar_t *c = buf; *c; c++)
    if (*c == L',') // decimal comma
      *c = L'.';
  double ms = _wtof(buf);
  job.opt.spikeMs = ms > 0 ? ms : -1;
  GetWindowTextW(C(IDC_SPIKES), buf, 64);
  int n = _wtoi(buf);
  job.opt.spikes = buf[0] ? std::min(std::max(n, 0), 1000) : 15; // empty = default, 0 = no details
  job.openReport = SendMessageW(C(IDC_OPENAFTER), BM_GETCHECK, 0, 0) == BST_CHECKED;
  if (!job.outDir.empty() && GetFileAttributesW(g_outDir.c_str()) == INVALID_FILE_ATTRIBUTES)
  {
    AppendLog(L_ERR, T(S_OUTDIR_MISSING) + g_outDir);
    return;
  }
  SetBusy(true);
  AppendLog(L_INFO, mode == MODE_CLOG ? T(S_START_CLOG) : mode == MODE_DAP ? T(S_START_DAP) : T(S_START_DROP));
  try
  {
    std::thread(run_job, std::move(job)).detach();
  }
  catch (...)
  {
    AppendLog(L_ERR, T(S_THREAD_FAIL));
    SetBusy(false);
  }
}

template <class T>
static void SafeRelease(T *&p)
{
  if (p)
  {
    p->Release();
    p = nullptr;
  }
}

static std::vector<std::wstring> PickFiles(HWND owner, bool dap)
{
  std::vector<std::wstring> res;
  IFileOpenDialog *dlg = nullptr;
  if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg))))
  {
    AppendLog(L_ERR, T(S_DLG_FAIL));
    return res;
  }
  COMDLG_FILTERSPEC clogSpec[] = {{T(S_FLT_CLOG), L"*.clog"}, {T(S_FLT_ALL), L"*.*"}};
  COMDLG_FILTERSPEC dapSpec[] = {{T(S_FLT_DAP), L"*.dap"}, {T(S_FLT_ALL), L"*.*"}};
  dlg->SetFileTypes(2, dap ? dapSpec : clogSpec);
  dlg->SetTitle(dap ? T(S_DLG_TITLE_DAP) : T(S_DLG_TITLE_CLOG));
  DWORD o = 0;
  dlg->GetOptions(&o);
  dlg->SetOptions(o | FOS_ALLOWMULTISELECT | FOS_FILEMUSTEXIST | FOS_FORCEFILESYSTEM);
  static bool firstClog = true;
  if (!dap && firstClog) // suggest the default War Thunder log folder once
  {
    firstClog = false;
    const wchar_t *def = L"C:\\WarThunder\\.game_logs";
    DWORD a = GetFileAttributesW(def);
    IShellItem *folder = nullptr;
    if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) &&
        SUCCEEDED(SHCreateItemFromParsingName(def, nullptr, IID_PPV_ARGS(&folder))))
    {
      dlg->SetFolder(folder);
      SafeRelease(folder);
    }
  }
  if (SUCCEEDED(dlg->Show(owner)))
  {
    IShellItemArray *arr = nullptr;
    if (SUCCEEDED(dlg->GetResults(&arr)))
    {
      DWORD cnt = 0;
      arr->GetCount(&cnt);
      for (DWORD i = 0; i < cnt; i++)
      {
        IShellItem *it = nullptr;
        if (SUCCEEDED(arr->GetItemAt(i, &it)))
        {
          PWSTR p = nullptr;
          if (SUCCEEDED(it->GetDisplayName(SIGDN_FILESYSPATH, &p)))
          {
            res.push_back(p);
            CoTaskMemFree(p);
          }
          SafeRelease(it);
        }
      }
      SafeRelease(arr);
    }
  }
  SafeRelease(dlg);
  return res;
}

static bool PickFolder(HWND owner, std::wstring &out)
{
  IFileOpenDialog *dlg = nullptr;
  if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg))))
    return false;
  DWORD o = 0;
  dlg->GetOptions(&o);
  dlg->SetOptions(o | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
  dlg->SetTitle(T(S_DLG_TITLE_DIR));
  bool ok = false;
  if (SUCCEEDED(dlg->Show(owner)))
  {
    IShellItem *it = nullptr;
    if (SUCCEEDED(dlg->GetResult(&it)))
    {
      PWSTR p = nullptr;
      if (SUCCEEDED(it->GetDisplayName(SIGDN_FILESYSPATH, &p)))
      {
        out = p;
        CoTaskMemFree(p);
        ok = true;
      }
      SafeRelease(it);
    }
  }
  SafeRelease(dlg);
  return ok;
}

static bool SetClipboardText(HWND owner, const std::wstring &text)
{
  bool open = false;
  for (int i = 0; i < 10 && !(open = OpenClipboard(owner) != 0); i++) // another program may be holding it
    Sleep(20);
  if (!open)
    return false;
  bool ok = false;
  size_t bytes = (text.size() + 1) * sizeof(wchar_t);
  if (HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes))
  {
    if (void *p = GlobalLock(mem))
    {
      memcpy(p, text.c_str(), bytes);
      GlobalUnlock(mem);
      ok = EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, mem);
    }
    if (!ok)
      GlobalFree(mem); // on success the clipboard owns it
  }
  CloseClipboard();
  return ok;
}

static bool has(const std::string &s, const char *what) { return s.find(what) != std::string::npos; }

static std::string lower(std::string s)
{
  for (auto &c : s)
    if (c >= 'A' && c <= 'Z')
      c += 32;
  return s;
}

static bool is_digit(char c) { return c >= '0' && c <= '9'; }
static bool is_hex(char c) { return is_digit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
static bool is_word(char c) { return is_digit(c) || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || (c & 0x80); }

// Hides addresses, long ids, e-mail-like words and the Windows user name.
static std::string mask_private(const std::string &in, const std::string &userLower)
{
  std::string s = in;
  if (userLower.size() >= 3)
  {
    std::string low = lower(s);
    for (size_t p = 0; (p = low.find(userLower, p)) != std::string::npos;)
    {
      s.replace(p, userLower.size(), "<user>");
      low.replace(p, userLower.size(), "<user>");
      p += 6;
    }
  }
  for (size_t p = 0; (p = lower(s).find("users", p)) != std::string::npos;) // C:\Users\name
  {
    p += 5;
    if (p >= s.size() || (s[p] != '\\' && s[p] != '/'))
      continue;
    size_t e = std::min(s.find_first_of("\\/\"'", p + 1), s.size());
    s.replace(p + 1, e - p - 1, "<user>");
  }
  std::string r;
  for (size_t i = 0; i < s.size();)
  {
    if (s[i] == ' ')
    {
      r += s[i++];
      continue;
    }
    size_t e = std::min(s.find(' ', i), s.size());
    std::string w = s.substr(i, e - i);
    i = e;
    if (w.size() > 1 && has(w, "@"))
    {
      r += "<id>";
      continue;
    }
    for (size_t k = 0; k < w.size();)
    {
      if (!is_word(w[k]))
      {
        r += w[k++];
        continue;
      }
      // a.b.c.d
      size_t n = k;
      int parts = 0;
      for (;;)
      {
        size_t d = n;
        while (d < w.size() && is_digit(w[d]))
          d++;
        if (d == n || d - n > 3)
          break;
        n = d;
        if (++parts == 4 || n >= w.size() || w[n] != '.')
          break;
        n++;
      }
      if (parts == 4 && (n >= w.size() || !is_word(w[n])))
      {
        r += "<ip>";
        k = n;
        continue;
      }
      size_t we = k;
      bool digits = true, hex = true;
      for (; we < w.size() && is_word(w[we]); we++)
      {
        digits = digits && is_digit(w[we]);
        hex = hex && is_hex(w[we]);
      }
      if ((digits && we - k >= 6) || (hex && we - k >= 16) || we - k >= 48)
        r += "<id>";
      else
        r.append(w, k, we - k);
      k = we;
    }
  }
  return r;
}

// Entries that differ only in numbers or names get the same key.
static std::string group_key(const std::string &s)
{
  std::string r;
  for (size_t i = 0; i < s.size();)
  {
    char c = s[i];
    char close = c == '(' ? ')' : c == '<' ? '>' : c == '"' ? '"' : c == '\'' ? '\'' : 0;
    if (close && !(c == '\'' && i && is_word(s[i - 1])))
    {
      size_t e = s.find(close, i + 1);
      if (e != std::string::npos && (c != '\'' || s.find(' ', i) > e)) // '...' may quote a whole message: keep that
      {
        r += c;
        r += close;
        i = e + 1;
        continue;
      }
    }
    if (is_digit(c))
    {
      while (i < s.size() && (is_hex(s[i]) || s[i] == '.' || s[i] == 'x'))
        i++;
      r += '#';
      continue;
    }
    r += c;
    i++;
  }
  return r.substr(0, 160);
}

static std::string cut_utf8(const std::string &s, size_t n)
{
  if (s.size() <= n)
    return s;
  while (n && (s[n] & 0xC0) == 0x80)
    n--;
  return s.substr(0, n) + "...";
}

// A decrypted .clog has millions of characters, so only a digest goes to the AI: hardware, lags,
// grouped errors / warnings and the way the session ended. Empty result = not a game log.
static std::string clog_digest(const std::string &log, const std::string &name, const std::string &userLower)
{
  struct Group { std::string tag, text, first, last; size_t count = 0; bool serious = false; };
  struct Lag { double ms; std::string time, what; };
  std::unordered_map<std::string, size_t> index;
  std::vector<Group> groups;
  std::vector<Lag> lags;
  std::map<std::string, std::pair<size_t, double>> lagTotals;
  std::vector<std::string> info;
  std::string lastTime, exitLine;
  size_t entries = 0;
  for (size_t i = 0; i < log.size();)
  {
    size_t e = std::min(log.find('\n', i), log.size());
    size_t b = i, le = e;
    i = e + 1;
    if (le > b && log[le - 1] == '\r')
      le--;
    // "  0.33 [D]  message"
    while (b < le && log[b] == ' ')
      b++;
    size_t t = b;
    while (t < le && is_digit(log[t]))
      t++;
    if (t == b || t + 3 >= le || log[t] != '.' || !is_digit(log[t + 1]) || !is_digit(log[t + 2]) || log[t + 3] != ' ')
      continue;
    std::string time = log.substr(b, t + 3 - b);
    size_t g = t + 4, ge = g;
    while (ge < le && log[ge] != ' ')
      ge++;
    std::string tag = log.substr(g, ge - g);
    while (ge < le && log[ge] == ' ')
      ge++;
    if (ge < le && log[ge] == '$') // thread number
    {
      size_t sp = ge;
      while (sp < le && log[sp] != ' ')
        sp++;
      if (sp - ge <= 5)
        ge = std::min(sp + 1, le);
    }
    std::string msg = log.substr(ge, std::min<size_t>(le - ge, 1000));
    entries++;
    lastTime = time;

    if (msg.compare(0, 14, "Exit with code") == 0)
      exitLine = time + " s: " + msg;
    if (entries < 20000 && info.size() < 20)
      for (const char *k : {"base game version", "Current game version:", "OS: ", "Physical memory:", "Page file:", "Logical processors:",
                            "DX12: Driver version", "DX12: NVIDIA GeForce version", "DX12: -> Description:", "DX12: -> Dedicated video memory:"})
        if (msg.compare(0, strlen(k), k) == 0 && !has(msg, "skipPreload") && std::find(info.begin(), info.end(), msg) == info.end())
          info.push_back(msg);

    if (tag == "LAG")
    {
      size_t p = msg.find(" lag ");
      if (p == std::string::npos)
        continue;
      double ms = atof(msg.c_str() + p + 5);
      std::string what = msg.substr(0, p);
      if (what.compare(0, 9, "WARNING: ") == 0)
        what.erase(0, 9);
      what = cut_utf8(mask_private(what, userLower), 100);
      lags.push_back({ms, time, what});
      auto &tot = lagTotals[what];
      tot.first++;
      tot.second = std::max(tot.second, ms);
      continue;
    }
    bool serious = tag == "[E]" || tag == "[F]" || has(msg, "[ERROR]");
    for (const char *k : {"DXGI_ERROR", "evice removed", "evice lost", "evice hung", "ut of memory", "nhandled exception", "atal error", "ssertion failed"})
      serious = serious || has(msg, k);
    if (!serious && tag != "[W]" && !has(msg, "failed to respond") && !has(msg, "byte code cache misses"))
      continue;
    std::string low = lower(msg);
    bool personal = false;
    for (const char *k : {"token", "jwt", "passw", "nick", "username", "user name", "login", "mail", "chat"})
      personal = personal || has(low, k);
    if (personal)
      continue;
    auto it = index.emplace(tag + group_key(msg), groups.size());
    if (it.second)
    {
      Group n;
      n.tag = tag;
      n.text = cut_utf8(mask_private(msg, userLower), 220);
      n.first = time;
      n.serious = serious;
      groups.push_back(n);
    }
    auto &grp = groups[it.first->second];
    grp.count++;
    grp.last = time;
  }
  if (!entries)
    return "";

  std::string R = "War Thunder log digest\n======================\n";
  R += "Source file : " + name + "\n";
  R += fmt("Log entries : %zu, session length: %s s\n", entries, lastTime.c_str());
  R += "Session end : " + (exitLine.empty() ? std::string("no \"Exit with code\" entry (crash, killed process, or the game was still running)") : exitLine) + "\n";
  for (auto &l : info)
    R += cut_utf8(l, 200) + "\n";

  R += fmt("\nLags reported by the game: %zu\n", lags.size());
  for (auto &l : lagTotals)
    R += fmt("  %s: %zu times, max %.1f ms\n", l.first.c_str(), l.second.first, l.second.second);
  std::stable_sort(lags.begin(), lags.end(), [](const Lag &a, const Lag &b) { return a.ms > b.ms; });
  if (!lags.empty())
    R += "Biggest lags (time since game start):\n";
  for (size_t k = 0; k < lags.size() && k < 25; k++)
    R += fmt("  %9s s  %8.1f ms  %s\n", lags[k].time.c_str(), lags[k].ms, lags[k].what.c_str());

  std::stable_sort(groups.begin(), groups.end(),
                   [](const Group &a, const Group &b) { return a.serious != b.serious ? a.serious : a.count > b.count; });
  const size_t MAX_GROUPS = 80;
  R += fmt("\nErrors and warnings: %zu kinds (errors first, then by count; similar entries are merged, one example each)\n", groups.size());
  R += "   count  first-last [s]        entry\n";
  for (size_t k = 0; k < groups.size() && k < MAX_GROUPS; k++)
    R += fmt("%8zu  %-20s  ", groups[k].count, (groups[k].first + "-" + groups[k].last).c_str()) + groups[k].tag + " " + groups[k].text + "\n";
  if (groups.size() > MAX_GROUPS)
    R += fmt("... %zu rarer kinds omitted\n", groups.size() - MAX_GROUPS);
  return R;
}

// The .dap report without folder paths and the machine's "Unique name".
static std::string report_for_ai(const std::string &rep)
{
  std::string body;
  bool header = true; // up to the first empty line
  for (size_t i = 0; i < rep.size();)
  {
    size_t e = std::min(rep.find('\n', i), rep.size());
    std::string ln = rep.substr(i, e - i);
    i = e + 1;
    if (!ln.empty() && ln.back() == '\r')
      ln.pop_back();
    if (ln.empty())
      header = false;
    if (header && ln.compare(0, 11, "Unique name") == 0)
      continue;
    if (header && (ln.compare(0, 11, "Source file") == 0 || ln.compare(0, 10, "executable") == 0))
    {
      size_t val = ln.find(": "), slash = ln.find_last_of("\\/");
      if (val != std::string::npos && slash != std::string::npos && slash > val)
        ln.erase(val + 2, slash - val - 1);
    }
    body += ln + "\n";
  }
  return body;
}

// Copies the last result, preceded by a question, ready to paste into an AI chat.
static void CopyForAi(HWND hwnd)
{
  std::vector<uint8_t> file;
  std::wstring err;
  if (g_lastOutput.empty() || !file_exists(g_lastOutput))
  {
    AppendLog(L_WARN, T(S_NO_OUTPUT));
    return;
  }
  if (!read_file(g_lastOutput, file, err))
  {
    LOG(L_ERR, T(S_READFAIL), err.c_str());
    return;
  }
  HCURSOR old = SetCursor(LoadCursorW(nullptr, (LPCWSTR)IDC_WAIT));
  std::string body(file.begin(), file.end());
  if (g_lastIsDap)
    body = report_for_ai(body);
  else
  {
    wchar_t user[257] = L"";
    DWORD n = 257;
    GetUserNameW(user, &n);
    body = clog_digest(body, to_u8(g_lastOutput.substr(g_lastOutput.find_last_of(L"\\/") + 1)), lower(to_u8(user)));
  }
  SetCursor(old);
  if (body.empty())
  {
    AppendLog(L_WARN, T(S_CLOG_NOTTEXT));
    return;
  }
  std::string all = to_u8(T(g_lastIsDap ? S_AI_PROMPT : S_AI_PROMPT_CLOG)) + "\n----------------------------------------\n" + body;
  std::string crlf;
  for (char c : all)
  {
    if (c == '\n')
      crlf += '\r';
    if (c) // a NUL would end the clipboard text
      crlf += c;
  }
  if (SetClipboardText(hwnd, to_w(crlf)))
    LOG(L_OK, T(S_AI_COPIED), crlf.size() / 1024.0);
  else
    AppendLog(L_ERR, T(S_AI_FAIL));
}

static HWND MakeCtl(HWND parent, const wchar_t *cls, const wchar_t *text, DWORD style, int id, DWORD ex = 0)
{
  HWND h = CreateWindowExW(ex, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, parent, (HMENU)(INT_PTR)id, g_inst, nullptr);
  SendMessageW(h, WM_SETFONT, (WPARAM)g_fontUi, TRUE);
  g_ctl[id - 100] = h;
  return h;
}

static int TextWidth(HWND h)
{
  wchar_t buf[512];
  int n = GetWindowTextW(h, buf, 512);
  HDC dc = GetDC(h);
  HGDIOBJ old = SelectObject(dc, g_fontUi);
  SIZE sz = {0, 0};
  GetTextExtentPoint32W(dc, buf, n, &sz);
  SelectObject(dc, old);
  ReleaseDC(h, dc);
  return sz.cx;
}

static int g_minW = 0;

static void Layout(HWND hwnd)
{
  RECT rc;
  GetClientRect(hwnd, &rc);
  int W = rc.right, H = rc.bottom;
  int m = S(10), bh = S(30), gap = S(8);
  int x = m, y = m;
  auto btnW = [&](int id) { return std::max(S(80), TextWidth(C(id)) + S(26)); };
  auto lblW = [&](int id) { return TextWidth(C(id)) + S(6); };
  auto put = [&](int id, int w, int h = 0, int dy = 0) {
    MoveWindow(C(id), x, y + dy, w, h ? h : bh, TRUE);
    x += w + gap;
  };
  // row 1: actions + language (right-aligned when there is room)
  put(IDC_CLOG, btnW(IDC_CLOG));
  put(IDC_DAP, btnW(IDC_DAP));
  put(IDC_SHOW, btnW(IDC_SHOW));
  put(IDC_AI, btnW(IDC_AI));
  put(IDC_CLEAR, btnW(IDC_CLEAR));
  int langW = S(150), langLbl = lblW(IDC_LBL_LANG);
  int row1 = x + langLbl + gap + langW + m;
  x = std::max(x, W - m - langW - gap - langLbl);
  put(IDC_LBL_LANG, langLbl);
  MoveWindow(C(IDC_LANG), x, y + S(3), langW, S(320), TRUE);
  // row 2: output folder
  x = m;
  y += bh + gap;
  int pickW = btnW(IDC_PICKDIR), resetW = btnW(IDC_RESETDIR);
  put(IDC_LBL_DIR, lblW(IDC_LBL_DIR));
  int rest = W - x - m - pickW - resetW - 2 * gap;
  put(IDC_OUTDIR, std::max(S(150), rest), S(24), S(3));
  put(IDC_PICKDIR, pickW);
  put(IDC_RESETDIR, resetW);
  // row 3: options
  x = m;
  y += bh + gap;
  put(IDC_LBL_SPIKEMS, lblW(IDC_LBL_SPIKEMS));
  put(IDC_SPIKEMS, S(55), S(24), S(3));
  put(IDC_LBL_SPIKES, lblW(IDC_LBL_SPIKES) + S(6));
  put(IDC_SPIKES, S(55), S(24), S(3));
  put(IDC_OPENAFTER, TextWidth(C(IDC_OPENAFTER)) + S(30));
  int themeLbl = lblW(IDC_LBL_THEME);
  int row3 = x + themeLbl + gap + langW + m;
  x = std::max(x, W - m - langW - gap - themeLbl);
  put(IDC_LBL_THEME, themeLbl);
  MoveWindow(C(IDC_THEME), x, y + S(3), langW, S(320), TRUE);
  g_minW = std::max(row1, row3);
  // log
  y += bh + gap;
  MoveWindow(g_log, m, y, std::max(10, W - 2 * m), std::max(10, H - y - m), TRUE);
}

// Captions differ in length between languages: widen the window when they do not fit.
static void GrowToFit(HWND hwnd)
{
  Layout(hwnd); // updates g_minW
  RECT c, w;
  GetClientRect(hwnd, &c);
  GetWindowRect(hwnd, &w);
  if (c.right < g_minW && !IsIconic(hwnd) && !IsZoomed(hwnd))
    SetWindowPos(hwnd, nullptr, 0, 0, w.right - w.left + g_minW - c.right, w.bottom - w.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

// language: remembered in HKCU\Software\WTDecrypter, default from the Windows UI language
static int DetectLang()
{
  DWORD v = 0, sz = sizeof(v);
  if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\WTDecrypter", L"Language", RRF_RT_REG_DWORD, nullptr, &v, &sz) == ERROR_SUCCESS &&
      v < (DWORD)LANG_COUNT)
    return (int)v;
  switch (PRIMARYLANGID(GetUserDefaultUILanguage()))
  {
    case LANG_POLISH: return 0;
    case LANG_GERMAN: return 2;
    case LANG_FRENCH: return 3;
    case LANG_ITALIAN: return 4;
    case LANG_SPANISH: return 5;
    case LANG_CZECH: return 6;
    case LANG_SLOVAK: return 7;
    case LANG_RUSSIAN: return 8;
    case LANG_UKRAINIAN: return 9;
    default: return 1; // English
  }
}

static void LoadTheme()
{
  DWORD v = 0, sz = sizeof(v);
  if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\WTDecrypter", L"Theme", RRF_RT_REG_DWORD, nullptr, &v, &sz) == ERROR_SUCCESS &&
      v <= THEME_SYSTEM)
    g_theme = (int)v;
}

static void SaveTheme()
{
  DWORD v = (DWORD)g_theme;
  RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\WTDecrypter", L"Theme", REG_DWORD, &v, sizeof(v));
}

static bool WantDark()
{
  HIGHCONTRASTW hc = {};
  hc.cbSize = sizeof(hc);
  if (SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0) && (hc.dwFlags & HCF_HIGHCONTRASTON))
    return false; // keep the system high contrast colors
  if (g_theme != THEME_SYSTEM)
    return g_theme == THEME_DARK;
  DWORD light = 1, sz = sizeof(light);
  RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"AppsUseLightTheme",
               RRF_RT_REG_DWORD, nullptr, &light, &sz);
  return light == 0;
}

static void FillThemeCombo()
{
  HWND cb = C(IDC_THEME);
  SendMessageW(cb, CB_RESETCONTENT, 0, 0);
  for (int id : {S_THEME_LIGHT, S_THEME_DARK, S_THEME_SYSTEM})
    SendMessageW(cb, CB_ADDSTRING, 0, (LPARAM)T(id));
  SendMessageW(cb, CB_SETCURSEL, (WPARAM)g_theme, 0);
}

static void ApplyTheme(HWND hwnd)
{
  g_dark = WantDark();
  if (!g_brBack)
  {
    g_brBack = CreateSolidBrush(DARK_BACK);
    g_brEdit = CreateSolidBrush(DARK_EDIT);
  }
  // Dark common controls have no public API; these uxtheme ordinals exist since Windows 10 1903 (build 18362).
  typedef int(WINAPI * SetPreferredAppModeFn)(int);
  typedef BOOL(WINAPI * AllowDarkModeForWindowFn)(HWND, BOOL);
  static SetPreferredAppModeFn setAppMode = nullptr;
  static AllowDarkModeForWindowFn allowDark = nullptr;
  static bool loaded = false;
  if (!loaded)
  {
    loaded = true;
    typedef LONG(WINAPI * RtlGetVersionFn)(OSVERSIONINFOW *);
    OSVERSIONINFOW vi = {};
    vi.dwOSVersionInfoSize = sizeof(vi);
    auto getVersion = (RtlGetVersionFn)(void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion");
    HMODULE ux = GetModuleHandleW(L"uxtheme.dll");
    if (ux && getVersion && getVersion(&vi) == 0 && vi.dwBuildNumber >= 18362)
    {
      setAppMode = (SetPreferredAppModeFn)(void *)GetProcAddress(ux, MAKEINTRESOURCEA(135));
      allowDark = (AllowDarkModeForWindowFn)(void *)GetProcAddress(ux, MAKEINTRESOURCEA(133));
    }
  }
  if (setAppMode)
    setAppMode(g_dark ? 2 : 3); // ForceDark : ForceLight
  auto setTheme = [&](HWND h, const wchar_t *dark) {
    if (allowDark)
      allowDark(h, g_dark);
    SetWindowTheme(h, g_dark ? dark : nullptr, nullptr);
  };
  if (allowDark)
    allowDark(hwnd, g_dark);
  for (int id : {IDC_CLOG, IDC_DAP, IDC_SHOW, IDC_AI, IDC_CLEAR, IDC_PICKDIR, IDC_RESETDIR, IDC_OPENAFTER, IDC_LOG})
    setTheme(C(id), L"DarkMode_Explorer");
  for (int id : {IDC_OUTDIR, IDC_SPIKEMS, IDC_SPIKES, IDC_LANG, IDC_THEME})
    setTheme(C(id), L"DarkMode_CFD");
  for (int id : {IDC_LANG, IDC_THEME}) // drop-down lists
  {
    COMBOBOXINFO ci = {};
    ci.cbSize = sizeof(ci);
    if (GetComboBoxInfo(C(id), &ci))
      setTheme(ci.hwndList, L"DarkMode_Explorer");
  }
  // the sunken system edge is always bright: in dark mode WM_ERASEBKGND draws a thin gray frame instead
  LONG_PTR ex = GetWindowLongPtrW(g_log, GWL_EXSTYLE);
  SetWindowLongPtrW(g_log, GWL_EXSTYLE, g_dark ? ex & ~(LONG_PTR)WS_EX_CLIENTEDGE : ex | WS_EX_CLIENTEDGE);
  SetWindowPos(g_log, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
  BOOL title = g_dark;
  DwmSetWindowAttribute(hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &title, sizeof(title));

  if (g_rich) // repaint the log with the colors of the new theme
  {
    SendMessageW(g_log, EM_SETBKGNDCOLOR, 0, g_dark ? DARK_LOG : RGB(255, 255, 255));
    SendMessageW(g_log, WM_SETREDRAW, FALSE, 0);
    SetWindowTextW(g_log, L"");
    for (auto &l : g_logLines)
      WriteLogLine(l.first, l.second);
    SendMessageW(g_log, WM_SETREDRAW, TRUE, 0);
  }
  RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN);
}

static void SaveLang()
{
  DWORD v = (DWORD)g_lang.load();
  RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\WTDecrypter", L"Language", REG_DWORD, &v, sizeof(v));
}

static void UpdateOutDirText();

static void ApplyLang()
{
  static const struct { int id, str; } map[] = {
    {IDC_CLOG, S_BTN_CLOG}, {IDC_DAP, S_BTN_DAP}, {IDC_SHOW, S_BTN_SHOW}, {IDC_CLEAR, S_BTN_CLEAR},
    {IDC_LBL_DIR, S_LBL_DIR}, {IDC_PICKDIR, S_BTN_PICK}, {IDC_RESETDIR, S_BTN_RESET},
    {IDC_LBL_SPIKEMS, S_LBL_SPIKEMS}, {IDC_LBL_SPIKES, S_LBL_SPIKES}, {IDC_OPENAFTER, S_CHK_OPEN}, {IDC_LBL_LANG, S_LBL_LANG},
    {IDC_LBL_THEME, S_LBL_THEME}, {IDC_AI, S_BTN_AI}};
  for (auto &e : map)
    SetWindowTextW(C(e.id), T(e.str));
  FillThemeCombo();
  SetWindowTextW(g_main, g_busy ? T(S_TITLE_BUSY) : T(S_TITLE));
  UpdateOutDirText();
  GrowToFit(g_main);
  InvalidateRect(g_main, nullptr, TRUE);
}

static void CreateUi(HWND hwnd)
{
  HDC dc = GetDC(hwnd);
  g_dpi = GetDeviceCaps(dc, LOGPIXELSY);
  ReleaseDC(hwnd, dc);
  g_fontUi = CreateFontW(-MulDiv(9, g_dpi, 72), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
  g_fontMono = CreateFontW(-MulDiv(9, g_dpi, 72), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, FIXED_PITCH, L"Consolas");

  MakeCtl(hwnd, L"BUTTON", T(S_BTN_CLOG), BS_PUSHBUTTON, IDC_CLOG);
  MakeCtl(hwnd, L"BUTTON", T(S_BTN_DAP), BS_PUSHBUTTON, IDC_DAP);
  MakeCtl(hwnd, L"BUTTON", T(S_BTN_SHOW), BS_PUSHBUTTON, IDC_SHOW);
  MakeCtl(hwnd, L"BUTTON", T(S_BTN_CLEAR), BS_PUSHBUTTON, IDC_CLEAR);
  MakeCtl(hwnd, L"STATIC", T(S_LBL_DIR), SS_LEFT | SS_CENTERIMAGE, IDC_LBL_DIR);
  MakeCtl(hwnd, L"EDIT", L"", ES_AUTOHSCROLL | ES_READONLY, IDC_OUTDIR, WS_EX_CLIENTEDGE);
  MakeCtl(hwnd, L"BUTTON", T(S_BTN_PICK), BS_PUSHBUTTON, IDC_PICKDIR);
  MakeCtl(hwnd, L"BUTTON", T(S_BTN_RESET), BS_CHECKBOX | BS_PUSHLIKE, IDC_RESETDIR);
  MakeCtl(hwnd, L"STATIC", T(S_LBL_SPIKEMS), SS_LEFT | SS_CENTERIMAGE, IDC_LBL_SPIKEMS);
  MakeCtl(hwnd, L"EDIT", L"0", ES_AUTOHSCROLL, IDC_SPIKEMS, WS_EX_CLIENTEDGE);
  MakeCtl(hwnd, L"STATIC", T(S_LBL_SPIKES), SS_LEFT | SS_CENTERIMAGE, IDC_LBL_SPIKES);
  MakeCtl(hwnd, L"EDIT", L"15", ES_AUTOHSCROLL | ES_NUMBER, IDC_SPIKES, WS_EX_CLIENTEDGE);
  MakeCtl(hwnd, L"BUTTON", T(S_CHK_OPEN), BS_AUTOCHECKBOX, IDC_OPENAFTER);
  MakeCtl(hwnd, L"STATIC", T(S_LBL_LANG), SS_RIGHT | SS_CENTERIMAGE, IDC_LBL_LANG);
  HWND cb = MakeCtl(hwnd, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, IDC_LANG);
  for (int i = 0; i < LANG_COUNT; i++)
    SendMessageW(cb, CB_ADDSTRING, 0, (LPARAM)g_str[S_LANG_NAME][i].c_str());
  SendMessageW(cb, CB_SETCURSEL, (WPARAM)g_lang.load(), 0);
  MakeCtl(hwnd, L"STATIC", T(S_LBL_THEME), SS_RIGHT | SS_CENTERIMAGE, IDC_LBL_THEME);
  MakeCtl(hwnd, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, IDC_THEME);
  FillThemeCombo();
  MakeCtl(hwnd, L"BUTTON", T(S_BTN_AI), BS_PUSHBUTTON, IDC_AI);
  EnableWindow(C(IDC_SHOW), FALSE);
  EnableWindow(C(IDC_AI), FALSE); // until there is a result

  g_rich = LoadLibraryW(L"Msftedit.dll") != nullptr;
  DWORD ls = WS_VSCROLL | WS_HSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | ES_AUTOHSCROLL;
  g_log = MakeCtl(hwnd, g_rich ? L"RICHEDIT50W" : L"EDIT", L"", ls, IDC_LOG, WS_EX_CLIENTEDGE);
  if (!g_log && g_rich) // very old system: fall back to a plain edit control
  {
    g_rich = false;
    g_log = MakeCtl(hwnd, L"EDIT", L"", ls, IDC_LOG, WS_EX_CLIENTEDGE);
  }
  SendMessageW(g_log, WM_SETFONT, (WPARAM)g_fontMono, TRUE);
  if (g_rich)
  {
    SendMessageW(g_log, EM_EXLIMITTEXT, 0, 0x7FFFFFFE);
    RevokeDragDrop(g_log); // let dropped files reach the main window
  }
  else
    SendMessageW(g_log, EM_SETLIMITTEXT, 0x7FFFFFFE, 0);
  UpdateOutDirText();
  DragAcceptFiles(hwnd, TRUE);
  ApplyTheme(hwnd);
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
  switch (msg)
  {
    case WM_CREATE:
      g_main = hwnd;
      CreateUi(hwnd);
      return 0;
    case WM_SIZE: Layout(hwnd); return 0;
    case WM_GETMINMAXINFO:
    {
      auto *mi = (MINMAXINFO *)lp;
      RECT r = {0, 0, std::max(S(600), g_minW), S(420)};
      AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
      mi->ptMinTrackSize.x = r.right - r.left;
      mi->ptMinTrackSize.y = r.bottom - r.top;
      return 0;
    }
    case WM_COMMAND:
      switch (LOWORD(wp))
      {
        case IDC_CLOG: StartJob(PickFiles(hwnd, false), MODE_CLOG); break;
        case IDC_DAP: StartJob(PickFiles(hwnd, true), MODE_DAP); break;
        case IDC_SHOW:
          if (g_lastOutput.empty() || !file_exists(g_lastOutput))
            AppendLog(L_WARN, T(S_NO_OUTPUT));
          else
          {
            std::wstring args = L"/select,\"" + g_lastOutput + L"\"";
            ShellExecuteW(hwnd, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
          }
          break;
        case IDC_AI: CopyForAi(hwnd); break;
        case IDC_CLEAR:
          g_logLines.clear();
          SetWindowTextW(g_log, L"");
          break;
        case IDC_PICKDIR:
        {
          std::wstring d;
          if (PickFolder(hwnd, d))
          {
            g_outDir = d;
            g_nextToFile = false;
            UpdateOutDirText();
            AppendLog(L_INFO, T(S_OUTDIR_SET) + d);
          }
          break;
        }
        case IDC_RESETDIR:
          g_nextToFile = !g_nextToFile; // plain on/off switch, never opens a dialog
          UpdateOutDirText();
          AppendLog(L_INFO, g_nextToFile ? std::wstring(T(S_OUTDIR_RESET))
                                         : T(S_OUTDIR_SET) + (g_outDir.empty() ? std::wstring(T(S_OUTDIR_ASK)) : g_outDir));
          break;
        case IDC_LANG:
          if (HIWORD(wp) == CBN_SELCHANGE)
          {
            int sel = (int)SendMessageW(C(IDC_LANG), CB_GETCURSEL, 0, 0);
            if (sel >= 0 && sel < LANG_COUNT && sel != g_lang.load())
            {
              g_lang = sel;
              SaveLang();
              ApplyLang();
              AppendLog(L_INFO, T(S_LANG_SET));
            }
          }
          break;
        case IDC_THEME:
          if (HIWORD(wp) == CBN_SELCHANGE)
          {
            int sel = (int)SendMessageW(C(IDC_THEME), CB_GETCURSEL, 0, 0);
            if (sel >= 0 && sel <= THEME_SYSTEM && sel != g_theme)
            {
              g_theme = sel;
              SaveTheme();
              ApplyTheme(hwnd);
            }
          }
          break;
      }
      return 0;
    case WM_NOTIFY:
    {
      auto *nh = (NMHDR *)lp;
      if (nh->idFrom == IDC_RESETDIR && nh->code == NM_CUSTOMDRAW)
        return DrawToggle((const NMCUSTOMDRAW *)lp);
      if (nh->idFrom == IDC_OPENAFTER && nh->code == NM_CUSTOMDRAW)
        return DrawDarkCheck((const NMCUSTOMDRAW *)lp);
      break;
    }
    case WM_ERASEBKGND:
    {
      if (!g_dark)
        break;
      RECT rc;
      GetClientRect(hwnd, &rc);
      FillRect((HDC)wp, &rc, g_brBack);
      GetWindowRect(g_log, &rc);
      MapWindowPoints(nullptr, hwnd, (POINT *)&rc, 2);
      InflateRect(&rc, 1, 1);
      HBRUSH frame = CreateSolidBrush(RGB(70, 70, 70));
      FrameRect((HDC)wp, &rc, frame);
      DeleteObject(frame);
      return 1;
    }
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX:
    case WM_CTLCOLORBTN:
    {
      if (!g_dark)
        break;
      bool field = msg == WM_CTLCOLOREDIT || msg == WM_CTLCOLORLISTBOX || (HWND)lp == C(IDC_OUTDIR) || (HWND)lp == g_log ||
                   (HWND)lp == C(IDC_SPIKEMS) || (HWND)lp == C(IDC_SPIKES); // disabled edits send CTLCOLORSTATIC
      SetTextColor((HDC)wp, IsWindowEnabled((HWND)lp) ? DARK_TEXT : RGB(120, 120, 120));
      SetBkColor((HDC)wp, field ? DARK_EDIT : DARK_BACK);
      return (LRESULT)(field ? g_brEdit : g_brBack);
    }
    case WM_SETTINGCHANGE: // Windows switched between light and dark (or high contrast)
      if (g_dark != WantDark())
        ApplyTheme(hwnd);
      break;
    case WM_DROPFILES:
    {
      HDROP hd = (HDROP)wp;
      UINT n = DragQueryFileW(hd, 0xFFFFFFFF, nullptr, 0);
      std::vector<std::wstring> files;
      for (UINT i = 0; i < n; i++)
      {
        UINT len = DragQueryFileW(hd, i, nullptr, 0);
        std::wstring p(len, 0);
        DragQueryFileW(hd, i, &p[0], len + 1);
        files.push_back(p);
      }
      DragFinish(hd);
      StartJob(files, MODE_AUTO);
      return 0;
    }
    case WM_APP_LOG:
    {
      auto *s = (std::wstring *)lp;
      AppendLog((int)wp, *s);
      delete s;
      return 0;
    }
    case WM_APP_DONE:
    {
      auto *d = (DoneInfo *)lp;
      SetBusy(false);
      if (!d->lastOutput.empty())
      {
        g_lastOutput = d->lastOutput;
        g_lastIsDap = d->lastIsDap;
        EnableWindow(C(IDC_AI), TRUE);
        EnableWindow(C(IDC_SHOW), TRUE);
      }
      if (!d->reportToOpen.empty())
        ShellExecuteW(hwnd, L"open", d->reportToOpen.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
      if (d->failed)
        MessageBeep(MB_ICONWARNING);
      delete d;
      return 0;
    }
    case WM_CLOSE:
      if (g_busy && MessageBoxW(hwnd, T(S_CLOSE_BUSY), L"WTDecrypter",
                                MB_YESNO | MB_ICONQUESTION) != IDYES)
        return 0;
      DestroyWindow(hwnd);
      return 0;
    case WM_DESTROY:
      g_main = nullptr;
      PostQuitMessage(0);
      return 0;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int nShow)
{
  g_inst = hInst;
  SetProcessDPIAware();
  std::vector<LangProblem> langProblems;
  LoadTranslations(langProblems);
  g_lang = DetectLang();
  LoadTheme();
  CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

  WNDCLASSEXW wc = {};
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = WndProc;
  wc.hInstance = hInst;
  wc.hCursor = LoadCursorW(nullptr, (LPCWSTR)IDC_ARROW);
  auto loadIcon = [&](int cx, int cy) {
    return (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(IDI_APPICON), IMAGE_ICON, GetSystemMetrics(cx), GetSystemMetrics(cy), LR_DEFAULTCOLOR);
  };
  wc.hIcon = loadIcon(SM_CXICON, SM_CYICON);
  wc.hIconSm = loadIcon(SM_CXSMICON, SM_CYSMICON);
  if (!wc.hIcon) // built without WTDecrypter.rc
    wc.hIcon = LoadIconW(nullptr, (LPCWSTR)IDI_APPLICATION);
  wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
  wc.lpszClassName = L"WTDecrypterWnd";
  RegisterClassExW(&wc);

  HDC dc = GetDC(nullptr);
  int dpi = GetDeviceCaps(dc, LOGPIXELSY);
  ReleaseDC(nullptr, dc);
  HWND hwnd = CreateWindowExW(WS_EX_ACCEPTFILES, wc.lpszClassName, T(S_TITLE), WS_OVERLAPPEDWINDOW,
                              CW_USEDEFAULT, CW_USEDEFAULT, MulDiv(1000, dpi, 96), MulDiv(640, dpi, 96), nullptr, nullptr, hInst, nullptr);
  if (!hwnd)
    return 1;
  GrowToFit(hwnd);
  ShowWindow(hwnd, nShow);
  UpdateWindow(hwnd);

  AppendLog(L_INFO, T(S_READY));
  AppendLog(L_DETAIL, T(S_HINT1));
  AppendLog(L_DETAIL, T(S_HINT2));
  AppendLog(L_DETAIL, T(S_HINT3));
  if (!g_rich)
    AppendLog(L_WARN, T(S_NO_RICH));
  for (size_t i = 0; i < langProblems.size() && i < 10; i++)
    LOG(L_WARN, T(S_LANG_FILE_ERR), langProblems[i].file.c_str(), langProblems[i].what.c_str());

  // files given on the command line / dropped onto the .exe
  int argc = 0;
  LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
  if (argv)
  {
    std::vector<std::wstring> files;
    for (int i = 1; i < argc; i++)
      files.push_back(argv[i]);
    LocalFree(argv);
    if (!files.empty())
      StartJob(files, MODE_AUTO);
  }

  MSG msg;
  while (GetMessageW(&msg, nullptr, 0, 0) > 0)
  {
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
  CoUninitialize();
  return 0;
}
