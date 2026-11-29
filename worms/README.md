# EutherPort för Worms Armageddon

Installera och starta **EutherPort · Worms Installer** på PS4. Installationsappen har eget titel-ID, EPRT02332, och samma ikon som Worms. När den hittar ett komplett, verifierat spelpaket under `/data/pkg/EutherPort-Worms-SLES02332.pkg` visar den vilken fil som ska installeras.

Vid första starten spelar appen ett musikintro och visar adressen till den lokala webbservern. Öppna **http://eutherport.local** på en dator på samma nät. Om port 80 är upptagen eller kräver särskilda rättigheter använder appen port 8080 och visar den i adressen. Om datorn saknar mDNS-stöd finns även en numerisk LAN-adress i den rullande texten.

1. Släpp din MODE2/2352-BIN för Worms Armageddon, europeiska utgåvan SLES-02332, i webbläsaren. BIN och CUE kan släppas tillsammans. Den här profilen använder skivspåret i BIN-filen.
2. Följ kopiering, kontroll av skivans SHA-256 och paketbygge på TV:n. Räkna med cirka 1,1 GiB ledigt för mellanfilen och det färdiga paketet, plus utrymme för installation av själva spelet.
3. När appen visar **Worms Armageddon is ready**, öppna konsolens Package Installer och välj **EutherPort-Worms-SLES02332.pkg**. Det är spelversion 0.13 med titel-ID WRMS02332.

## Lokalt bygge

Kräver samma OpenOrbis-SDK som Worms-porten, CMake, Python 3 med Pillow och cryptography samt en lokal referenskatalog med 0.13-paketet och dess app0. Kör från OrbisRecompProvisioner-repots rot.

```sh
bash scripts/build-ps4.sh
python worms/package_installer.py /sökväg/till/PS1_2_PS4/build/disc-96f0bad58b1d18a9-v013
```

Installeraren skapas i `build-ps4/IV0000-EPRT02332_00-WORMSINSTALL0001.pkg`. Receptgeneratorn verifierar och utelämnar de kompletta dataområdena för disc.bin, boot.exe och menu.xa i referenspaketet. Receptet behåller paketmetadata och den kompilerade porten. PS4-programmet strömmar skivan från disk, tar fram startfilens användarsektorer och menymusikens XA-grupper, och skriver ett nytt paket till en temporär fil. Först efter verifiering av hela paketets SHA-256 får filen sitt slutnamn. Den temporära skivkopian tas bort vid lyckat bygge. Receptet gäller en bestämd skivutgåva och en bestämd portversion.

## Test av 0.01

Installeraren omfattar 13 107 200 byte. Hela filen återlästes via FTP med SHA-256 `15f7ade559394e55ce84d544a19ce8b04a6bab68814de8d6e9e83fa0b2da8826`. I shadPS4 kunde Firefox öppna eutherport.local på reservporten, välja originalets BIN och slutföra överföringen. Konsolbilden visade paketbyggets förlopp och slutfilens namn. Slutpaketets 578 486 272 byte matchade Worms 0.13 byte för byte med SHA-256 `38264d5f554b78bed88e7a652a60c33fff481ea63db674d2dc08285ef2b62359`. Intro, uppladdning och paketskapande på fysisk PS4 återstår att prova.
