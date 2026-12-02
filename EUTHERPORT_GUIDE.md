# EutherPort · Standard & Bygguide för Zero-Copyright PS4-Installers

Denna guide beskriver det kompletta **EutherPort**-mönstret (beprövat i bl.a. *StarCraft: Brood War PS4* och *Messiah PS4*) för att skapa en **100 % publik, noll-copyright PS4-installer** som bygger det färdiga spelet lokalt i spelarens webbläsare direkt från spelarens egna skivor eller spelmapp.

---

## 1. Grundkrav för varje EutherPort-installer

1. **0 byte upphovsrättsskyddad kod eller speldata i installern**
   - Inga `.exe`, `.dll`, `.mpq`, lyftade `chunk_*.c` / `dispatch.c` eller spelresurser får någonsin ligga i installer-PKG:n eller i Git-repot.
   - Endast ren runtime (`.o`), publika SDK-headers, WASM-verktygskedjan (`python.wasm`, `clang`, `lld`, `memfs`, `create-fself.wasm`), ren lyftarkod (`lift_x86.py` + `x86_decode.py`), `game.recipe` (där `eboot.bin` är strippad) samt egen originalgrafik och originalmusik ingår.
2. **Tvåspråkigt gränssnitt: Svenska (SV) & Engelska (EN)**
   - Webbsidan (`site.html`) ska alltid ha en tydlig **SV / EN**-växlare i övre högra hörnet (sparad i `localStorage`, t.ex. `eutherport_lang`) där samtliga texter, knappar, felmeddelanden och statusrader översätts.
3. **Egen originalmusik & demoscene-känsla på både PS4 och PC**
   - **PS4 (TV):** 4-kanals PAL ProTracker `.mod` (komponerad i Python och uppspelad via `TrackerAudio`, `Triangel` = mute/unmute) + 60 FPS cracktro-UI med egen 192×192 BGRA-artwork, mDNS (`http://eutherport.local`) och QR-kod.
   - **PC-webbläsare:** Samma låt renderad till `music.ogg` (via `openmpt123` + `ffmpeg -c:a libvorbis`) med **Spela/Pausa musik**-knapp och **live Web Audio API FFT-equalizer** + animerad temabakgrund (fullskärms-`bg.jpg`, omslagsbild `art.png` och temafärgat rutnät/partiklar).
4. **Egen originalgrafik (`icon0.png` 512×512 + `pic1.png` 1920×1080)**
   - 24-bitars RGB PNG anpassad till spelets tema, inklusive en tydlig DualShock 4-kontrollguide på `pic1.png`.
   - Unikt `TITLE_ID` per installer (t.ex. `EPRT00001`, `EPRT00002`, ...) så flera EutherPort-installers kan ligga installerade samtidigt på samma PS4.
5. **Direkt stöd för CD/DVD-avbilder (`.iso` / rå `.bin`) — inget Windows krävs**
   - Många spelare har fysiska skivor/avbilder men inget gammalt Windows för att köra original-installern.
   - Installern bör därför i första hand låta spelaren välja sina **`.iso` / `.bin`-avbilder direkt i webbläsaren** (via `File.slice()` utan att ladda hela skivan i RAM), med stöd för både standard 2048-byte ISO9660 och råa 2352-byte Mode1/Mode2 `.bin`-sektorer, automatisk skivigenkänning (t.ex. både grundspel + expansion i samma app) och inbyggd extraktor för arkivformat (t.ex. MPQ/PKWARE/zlib i ren JS).
   - Erbjud även **Välj mapp** (`webkitdirectory`) och **Välj .ZIP** / drag-and-drop som komplement.

---

## 2. Teknisk Pipeline (Steg för Steg)

### Steg 1 — Ren Python-lyftare (`--pure` / `RECOMP_PURE_DECODER=1`)
- Lyftaren måste kunna köras i **`python.wasm`** utan C-bindningar (t.ex. ren Python x86-avkodare `x86_decode.py` som ger 0 diffs mot Capstone).
- Om spelet består av **flera binärer** (t.ex. `StarCraft.exe` + `storm.dll` + `smackw32.dll` + `standard.snp` i *Brood War*), skicka extra DLL/SNP-filer via `filesMap` i `worker.js` till `/work/` och skicka huvud-EXE:n som `exeBytes` till `GradiusTranslator.translateElf(...)`.

### Steg 2 — Förbered ren runtime & referens-EBOOT
1. `prepare_inputs.py`:
   - Samlar publika header-beroenden (`clang -M`) → `headers.tar.gz`.
   - Samlar endast rena, förkompilerade PS4-runtime-objekt (`llvm-strip --strip-debug`) + OpenOrbis `crt1.o`, `link.x` och nödvändiga `libSce*.so`/`libc.a` → `link.tar.gz`. (Kontrollera alltid att inga `chunk_*.o` eller `dispatch.o` läcker in!)
2. `compile_all.py`:
   - Kör lyftaren med `--pure` och kompilerar alla genererade C99-enheter (`dispatch.c` + `chunk_00..15.c`) i `wasm-clang` och skriver `objects.tsv` (storlek + SHA-256).
3. `link_game.cjs`:
   - Länkar i `wasm-ld` + konverterar ELF → FSELF i `create-fself.wasm` och skriver `fixture/eboot.bin` + `executable.tsv` (storlek + SHA-256).

### Steg 3 — Skapa `game.recipe` (strippad PKG-mall)
- Bygg en privat referens-spel-PKG från WASM-länkade `fixture/eboot.bin`.
- Kör `package_recipe.py` som dekrypterar PFS med AES-XTS, lokaliserar exakt `eboot.bin`-spannet och ersätter det med en tom markör (`kind=1, size`) → `game.recipe` (0 byte upphovsrättsskyddad spelkod!).

### Steg 4 — PS4-installer (`main.cpp` + `game_package.cpp`)
- `GET /` → serverar `site.html`, `GET /build/*` → serverar WASM-verktygskedja, `worker.js`, `iso_mpq.js`, `art.png`, `bg.jpg`, `music.ogg`, `objects.tsv`, `executable.tsv`.
- **`GET /has?path=...&size=...`** (smart hoppa-över!): Låter webbläsaren fråga om stora filer (t.ex. 540 MB `install.exe` eller `.mpq`) redan finns i `/data/<spel>/` med exakt rätt storlek **innan** de packas upp ur `.iso`/`.bin` eller skickas över LAN.
- `POST /upload/file?path=...` → strömmar spelfiler i 256 KB-block till `/data/<spel>/` (atomisk `.part` → `rename`).
- `POST /upload/eboot.bin` → verifierar storlek + SHA-256 mot `executable.tsv`, monterar slutpaketet `/data/pkg/EutherPort-<Spel>.pkg` med hårdvaru-AES-NI XTS-kryptering (`game_package.cpp`) och verifierar slutlig PKG SHA-256.

### Steg 5 — Webbläsar-pipelinen (`site.html` + `worker.js`)
1. Extrahera/verifiera spelbinärernas SHA-256 lokalt.
2. Kolla **IndexedDB-cache** för redan kompilerade `.o`-objekt (gör ombyggen blixtsnabba).
3. Lyft i `python.wasm` → kompilera saknade C99-enheter parallellt i upp till 4 Web Workers (`wasm-clang`) → verifiera varje objekts SHA-256 mot `objects.tsv`.
4. Länka `eboot.bin` i `wasm-ld` + `create-fself.wasm` → verifiera mot `executable.tsv`.
5. Skicka speldata till `/data/<spel>/` (hoppa över befintliga via `/has`), skicka `eboot.bin`, och låt PS4:an montera `/data/pkg/EutherPort-<Spel>.pkg`.

### Steg 6 — Automatisk end-to-end-verifiering innan release
- Kör host-binären av installern lokalt, ladda upp `fixture/eboot.bin` mot `POST /upload/eboot.bin` och verifiera att den monterade PKG:n är **100 % bit-identisk** (samma SHA-256) med referens-PKG:n och passerar `PkgTool.Core pkg_validate` (`29/29 [OK]`).
- Testa även `iso_mpq.js` i Node.js mot riktiga `.iso`/`.bin`-avbilder för att garantera bit-identisk extraktion.
