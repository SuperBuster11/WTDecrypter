# WTDecrypter

Mały program dla Windows do plików diagnostycznych gry War Thunder:

- **`.clog` → `.txt`**: odszyfrowuje logi gry do zwykłego tekstu,
- **`.dap` → `.report.txt`**: analizuje zrzuty profilera daProfiler (ring i spikes): czasy klatek, zacięcia i operacje, które zajęły najwięcej czasu,
- **Kopiuj dla AI**: kopiuje do schowka ostatni wynik z gotowym pytaniem, do wklejenia w dowolnym czacie AI.

*[English version below](#english)*

## Uruchomienie

1. Rozpakuj całą paczkę `WTDecrypter-x64.zip` do dowolnego folderu.
2. Uruchom `WTDecrypter.exe`. Nie trzeba niczego instalować.

Potrzebny jest 64-bitowy Windows 10 lub 11. Program nie jest podpisany cyfrowo, więc Windows może przy pierwszym uruchomieniu pokazać ostrzeżenie SmartScreen.

## Jak używać

1. Wybierz pliki przyciskiem **Konwertuj .clog** lub **Analizuj .dap** albo przeciągnij je na okno. Logi są zwykle w folderze `.game_logs` w katalogu gry.
2. Wynik powstaje obok pliku źródłowego. Inny folder ustawisz przyciskiem **Wybierz…**, a przycisk **Obok pliku** włącza i wyłącza zapis obok źródła.
3. Aby zapytać AI, kliknij **Kopiuj dla AI** i wklej tekst do czatu (Ctrl+V).

| Ustawienie | Znaczenie |
|---|---|
| Próg zacięcia [ms] | od ilu milisekund klatka liczy się jako zacięcie; 0 = automatycznie |
| Opisać zacięć (max) | ile zacięć opisać szczegółowo w raporcie |
| Język | 10 języków interfejsu; raport `.dap` jest zawsze po angielsku |
| Motyw | jasny, ciemny lub zgodny z systemem |

## Prywatność

Program działa lokalnie i niczego nie wysyła. Zapisuje tylko pliki wynikowe oraz język i motyw w rejestrze (`HKCU\Software\WTDecrypter`).

„Kopiuj dla AI” stara się pominąć dane osobiste, takie jak nazwa użytkownika Windows, adresy IP i identyfikatory. To filtr automatyczny, więc przejrzyj tekst przed wklejeniem. Odszyfrowany plik `.txt` **nie jest** filtrowany i może zawierać dane konta, dlatego nie udostępniaj go publicznie.

## Tłumaczenia

Teksty są w plikach `lang\<kod>.json` (UTF-8). Zmiany działają po ponownym uruchomieniu programu. Zachowaj znaczniki takie jak `%d` czy `%ls`. Gdy pliku brakuje, program używa tekstów wbudowanych.

## Kompilacja

Otwórz `WTDecrypter.slnx` w Visual Studio z obsługą C++ (projekt używa zestawu narzędzi v145), wybierz **Release | x64** i skompiluj. Dodatkowe biblioteki nie są potrzebne. Wynik: `x64\Release\WTDecrypter.exe` i folder `lang`.

## Podziękowania i źródła

- **Odszyfrowywanie `.clog`**: algorytm i klucz pochodzą ze skryptu [clog-decrypter](https://github.com/cyberofficial/clog-decrypter), którego autorem jest [cyberofficial](https://github.com/cyberofficial). Tutaj zostały przepisane na C++.
- **Format `.dap`**: odczytany na podstawie publicznego kodu [Dagor Engine](https://github.com/GaijinEntertainment/DagorEngine) firmy Gaijin.

---

## English

A small Windows tool for War Thunder diagnostic files:

- **`.clog` → `.txt`**: decrypts game logs to plain text,
- **`.dap` → `.report.txt`**: analyses daProfiler captures (ring and spikes): frame times, stutters and the most expensive operations,
- **Copy for AI**: copies the last result with a ready-made question, to paste into any AI chat.

**Run:** unpack the whole `WTDecrypter-x64.zip` and start `WTDecrypter.exe` (64-bit Windows 10 or 11, nothing to install). The program is not digitally signed, so SmartScreen may show a warning. The interface starts in Polish; choose another language in the list at the top right.

**Use:** pick files with the buttons or drop them on the window. Logs are usually in the `.game_logs` folder of the game. Results are saved next to the source file unless you choose another folder.

**Privacy:** everything runs locally and nothing is sent. "Copy for AI" tries to leave out personal data, but check the text before pasting it. The decrypted `.txt` is **not** filtered and may contain account data, so do not post it publicly.

**Build:** open `WTDecrypter.slnx` in Visual Studio with C++ support (toolset v145) and build **Release | x64**.

**Credits:** the `.clog` decryption algorithm and key come from [clog-decrypter](https://github.com/cyberofficial/clog-decrypter) by [cyberofficial](https://github.com/cyberofficial), rewritten here in C++. The `.dap` format was worked out from the public source code of [Dagor Engine](https://github.com/GaijinEntertainment/DagorEngine) by Gaijin.

---

Projekt nieoficjalny, niezwiązany z Gaijin Entertainment. / Unofficial project, not affiliated with Gaijin Entertainment.
