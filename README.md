# OrbisRecompProvisioner

Återanvändbart C/C++-ramverk för **Orbis OS (PS4, OpenOrbis / GoldHEN)** som hanterar första-gångs-installation av speldata för statiskt rekompilerade spelportar **utan att någon upphovsrättsskyddad speldata distribueras i den publika `.pkg`-filen**.

## EutherPort · Standard & Bygguide (WASM + Zero-Copyright + ISO/BIN)

För nya spelportar (t.ex. *StarCraft: Brood War PS4*, *Messiah PS4*) som bygger `eboot.bin` lokalt i spelarens webbläsare direkt från `.iso`/`.bin`-skivor eller PC-mapp — med SV/EN-språkväxlare, egen `.mod`/`.ogg`-musik + FFT-equalizer och AES-XTS-montering på PS4 — se **[EUTHERPORT_GUIDE.md](EUTHERPORT_GUIDE.md)**.

## EutherPort för Worms Armageddon

Worms-installationsappen bygger det fullständiga spelets PKG på konsolen från spelarens BIN-fil. [Bygg och använd Worms Installer](worms/README.md).

## Flöde & Arkitektur

1. Din rekompilerade port anropar `Provisioner_EnsureGameData(manifest)` direkt i `main()`.
2. Ramverket verifierar alla filer i `/data/recomp/<TitleID>/` (filstorlekar + SHA-256).
   - **Redan komplett:** Returnerar `true` direkt utan fördröjning och utan att initiera video/ljud/nätverk.
   - **Saknad / ofullständig data:** Startar provisioneringsläget:
     - **Inbäddad LAN HTTP-server (`0.0.0.0:8080`, ren HTTP):** Hämtar PS4:ans lokala IPv4 via `sceNetCtlGetInfo` (med `getifaddrs`-fallback), serverar en inbäddad HTML5/JS/CSS single-page-app direkt från RAM med SV/EN-instruktioner, drag-and-drop/filväljare/mappväljare som strömmar filer i 256 KB-block direkt till `/data/recomp/<TitleID>/`, valfri inbyggd XISO- och ZIP-uppackning, `GET /status` JSON-API och en inbyggd Web Audio-chiptune-synth med mute-knapp.
     - **PS4 60 FPS Cracktro-UI (`sceVideoOut`):** 1280×720 trippelbuffrad demoscene-vy med plasma, 3D-stjärnfält, kopparbars, sinus-scroller, tydlig URL (`http://<PS4_IP>:8080`), **genererad QR-kod** (`qrcodegen`), realtids-progress bar, överföringshastighet (MB/s) och filchecklista.
     - **Tracker-musik (`sceAudioOut`):** Inbyggd 4-kanals ProTracker `.mod`-spelare (48 kHz stereo float, 256-samplingsblock i egen `scePthread`-tråd, samma mönster som *Gears of War 2 PS4*) med inbyggd chiptune-loop (eller egen `.mod` via manifestet). Stänger ljudporten rent innan spelet bootar.
     - **Valfri minimal fPKG-byggare + GoldHEN RPI:** Kan packa en minimal spel-`.pkg` (`eboot.bin`, `param.sfo`, `icon0.png`, `pic1.png` — ej den stora speldatan i `/data/recomp/<TitleID>/`) till `/data/pkg/<TitleID>_game.pkg`, trigga installation via `POST http://127.0.0.1:12800/api/install` och städa bort temporär `.pkg` efter bekräftad installation. Alternativt `CompletionMode::kDirectBootAfterProvision` för direkt uppstart.

---

## Koppla in ett spel på 10 rader kod (exempel: *Otomedius Excellent* `4B4E083A`)

Lägg till `add_subdirectory(OrbisRecompProvisioner)` i din `CMakeLists.txt` och länka mot `OrbisRecompProvisioner::OrbisRecompProvisioner`:

```cpp
#include "OrbisRecompProvisioner/Provisioner.h"

int main() {
    orbis_provisioner::GameManifest manifest{
        .title = "Otomedius Excellent",
        .title_id = "4B4E083A",
        .instructions_sv = "Släpp din lagliga Otomedius Excellent .iso/.xiso eller default.xex här.",
        .instructions_en = "Drop your legal Otomedius Excellent .iso/.xiso or default.xex here.",
        .required_files = {{"default.xex", 0, ""}},
        .completion_mode = orbis_provisioner::CompletionMode::kDirectBootAfterProvision,
    };
    if (!orbis_provisioner::Provisioner_EnsureGameData(manifest)) return 1;
    // Boot recompiled game from /data/recomp/4B4E083A/...
}
```

---

## Bygga & Testa

### 1. Host-bygge & automatiserad testsvit (Linux)
```bash
cmake -S . -B build-host -DCMAKE_BUILD_TYPE=Release
cmake --build build-host -j
ctest --test-dir build-host --output-on-failure
```

### 2. Bygga PS4 `eboot.bin` med OpenOrbis SDK
Matchar kompilatorflaggor, `link.x` och Orbis-bibliotek från `gears-of-war-2-ps4`:
```bash
./scripts/build-ps4.sh
```
Resultat: `build-ps4/app/eboot.bin` samt `build-ps4/app/sce_module/{libc,libSceFios2}.prx`.

### 3. Testa i `shadPS4` eller på riktig PS4
```bash
# Exempel med shadPS4:
/path/to/shadps4 -g build-ps4/app/eboot.bin -f false
```
Öppna sedan `http://<PS4_IP>:8080` (eller `http://127.0.0.1:8080` vid lokalt test) i webbläsaren eller scanna QR-koden på skärmen.
