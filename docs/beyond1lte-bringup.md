# iOS 16 (XNU) na Galaxy S10 (SM-G973F, Exynos 9820): `beyond1lte`

Status, 2026-12-08: **nic nie jest jeszcze sprawdzone na telefonie.** Port jest
złożony z istniejącego portu S7 (`herolte`) i daje się zbudować: patche XNU
nakładają się czysto, loader i probe kompilują się z `-Werror`, ADT się
generuje, a loader przeszedł test w QEMU (zejście z EL2 do EL1, odczyt FDT,
sprawdzenie okna RAM, skok do XNU z wyłączonym MMU). Cel na teraz: XNU
bootuje do konsoli i montuje root z UFS. GPU nie ma (renderowanie na CPU).

## Sprzęt (źródła: Lineage kernel 9820, uniLoader, ios-b1lte docs/device-facts.md)

| Co | Wartość |
| --- | --- |
| CPU | A55 MPIDR 0x0-0x3 (boot 0x0), A75 0x4-0x5, Mongoose M4 0x100-0x101 |
| SMP | PSCI CPU_ON `0xC4000003` przez SMC (tak jak ios-b1lte, build 0085: 8 rdzeni). Firmware chce adresu wejścia poniżej 4 GiB, więc SweetCPU skacze przez trampolinę `0x8fffe000` |
| RAM | banki 0x80000000-0xBAB00000, 0xC0000000-0xE0000000, 0xE1900000-0x100000000, 0x880000000-0xA00000000. XNU dostaje 0x900000000 + 1,5 GiB (`--mem-mb`). Nad 0x9FD800000 leży `el2_earlymem` |
| TCR IPS | XNU ustawia 40/42 bity, czyli adresy nad 32 GiB są osiągalne |
| GIC-400 | dystrybutor 0x10101000, interfejs CPU 0x10102000, vtimer INTID 27, zegar 26 MHz |
| Ekran | bufor S-Boota 0xca000000, 1440x3040 ARGB8888, DECON_F 0x19030000 |
| UFS | 0x13D60000, vendor HCI +0x1100, wpisy PRDT FMP po 128 B, długość PRDT = n*16+16 (autodetekcja przy starcie) |
| PMU | 0x15860000; restart do recovery: INFORM2 +0x808 = 0x12345678, INFORM3 +0x80c = 0x12345674, SYSIP_DAT0 +0x810 = 0xff, SWRESET +0x3a00 bit 1 |
| Przyciski | GPA0-3 głośniej, GPA0-4 ciszej, GPA0-6 Bixby, GPA2-4 zasilanie (ALIVE 0x15850000) |
| Partycje | `boot` = sda14 (57671680 B), `userdata` = sda34 (sprawdź u siebie: `ls -l /dev/block/by-name/`) |
| Dotyk | sec_ts Y771, hsi2c@104B0000, adres 0x48 (brak sterownika w XNU) |

## Co zmienia port

- `xnu/patches/0400-beyond1lte-board.patch`: konfiguracja `MACHINE_CONFIG=BEYOND1LTE`
  (dziedziczy po HEROLTE), stałe płytki w `A5XELTE.h`, przyciski
  `bsd/dev/beyond1lte_keys.c`, UFS z parametrami z ADT, wyłączone sterowniki S7
  bez odpowiednika na S10 (GPU Mali-T880, bateria, dotyk S7, DECON vsync).
- `shim/beyond1lte/`: `probe.Image` (etap 0) i `xnu_boot.Image` (loader XNU).
- `tools/mkadt_beyond1lte.py`: drzewo urządzeń Apple dla S10.
- `tools/beyond1lte-pack-boot.py`: przepakowanie stockowego `boot.img` (nagłówek v0/v1/v2).
- `.github/workflows/xnu.yml`: push na gałąź `beyond1lte` buduje `BEYOND1LTE`.

## Zanim cokolwiek zapiszesz

1. Bootloader odblokowany (OEM unlock), TWRP, vbmeta z wyłączoną weryfikacją.
2. W TWRP zrób kopię `boot` i **EFS** (IMEI) i trzymaj je poza telefonem.
3. Próby XNU zapisują **tylko** `boot`. Nigdy EFS, RECOVERY ani partycji bootloadera.
   Root iOS do `userdata` to osobna, świadoma decyzja (kasuje Androida).

```sh
adb shell dd if=/dev/block/by-name/boot of=/tmp/boot-stock.img
adb pull /tmp/boot-stock.img
python3 tools/beyond1lte-pack-boot.py info boot-stock.img
```

## Etap 0: probe (bez XNU)

Sprawdza, w jakim stanie S-Boot oddaje sterowanie: EL, MPIDR, zakresy RAM z FDT,
czy okno XNU i strona logu 0x8ffff000 są wolne, czy CPU ma LSE. Wypisuje to na
ekranie i po 90 s sam restartuje do recovery (TWRP).

```sh
cd shim/beyond1lte && sh build.sh && cd ../..     # clang + ld.lld, albo CROSS=aarch64-linux-gnu-
python3 tools/beyond1lte-pack-boot.py pack boot-stock.img shim/beyond1lte/out/probe.Image probe-boot.img
adb push probe-boot.img /tmp/ && adb shell dd if=/tmp/probe-boot.img of=/dev/block/by-name/boot
```

Zrób zdjęcie ekranu. Jeśli okno lub strona logu są zajęte, trzeba zmienić
adresy w `xnu_boot.c` / `mkadt_beyond1lte.py` przed etapem 1.

## Etap 1: XNU

1. Fork repo, gałąź `beyond1lte`, włącz Actions. Push buduje `BEYOND1LTE`
   (albo uruchom workflow **xnu** ręcznie z `machine_config` = `BEYOND1LTE`).
   Pobierz artefakt `xnu-kernel-macos-*`: `kernel.development.beyond1lte`.
2. ADT i payload:

```sh
python3 tools/mkadt_beyond1lte.py b1.adt --cpus 8 [--donor research/ipsw-x/d22ap.adt]
CMDLINE="debug=0xc keepsyms=1 -noprogress cpus=1 rd=ufsroot0 ufsprobe=1 wdt=-1 -wdt_no_pmu vm_compression_limit=98304 b1twrp=600"
python3 tools/mkpayload.py kernel.development.beyond1lte b1.adt payload.bin --cmdline "$CMDLINE"
python3 tools/beyond1lte-pack-boot.py pack boot-stock.img shim/beyond1lte/out/xnu_boot.Image \
  xnu-boot.img --append payload.bin
```

3. Zapisz tylko `boot` (jak wyżej). Najpierw `cpus=1`; potem `cpus=8`.
4. Bez `ufsrw=1` jądro niczego nie zapisuje na UFS, więc przy pierwszych
   próbach log jest tylko na ekranie (konsola na buforze 0xca000000): rób
   zdjęcia. Loader przed skokiem pisze status na ekranie i w stronie
   0x8ffff000 (`XNXB1LT1`, słowa 77-93). `ufsprobe=1` wypisuje tablicę GPT
   bez zapisu. Trwały log (`herolog`, koniec `userdata`) działa dopiero z
   `ufsrw=1`, czyli w etapie 2, gdy Androida na `userdata` już nie ma:
   `HERO_USERDATA=/dev/block/by-name/userdata python3 tools/herolte-log-pull.py adb log.txt`.

Bez `--donor` ADT ma minimalny `/product`: jądro wstanie, ale MobileGestalt
i SpringBoard potrzebują prawdziwego drzewa z IPSW iPhone X.

## Etap 2: root iOS

Root HFSX (20 GiB) buduje się tak jak dla S7 (`docs/herolte-howto.md`, krok 2), ale
bez `herogl`/`sweetfb_gpu` (brak GPU) i bez paczki GPU w drop zone. Zapis do
`userdata` kasuje Androida:

```sh
HERO_USERDATA=/dev/block/by-name/userdata python3 tools/herolte-flash-root.py adb root.img.gz.part00 root.img.gz.part01 root.img.gz.part02
```

Potem `rd=ufsroot0 ufsrw=1 rootrw=1` w CMDLINE. Dotyk S10 nie działa jeszcze,
przyciski tak.

## Boot-args portu

| Arg | Domyślnie | Znaczenie |
| --- | --- | --- |
| `b1keys=0` | 1 | wyłącza wątek przycisków |
| `b1keys_bixby=0` | 1 | Bixby nie działa jako Home |
| `b1keys_swap=1` | 0 | zamienia głośniej/ciszej |
| `b1twrp=N` | 0 | po N s restart do recovery (bezpiecznik na pierwsze próby) |
| `ufsroot=NAZWA` | `userdata` | partycja z rootem (bez rozróżniania wielkości liter) |
| `ufsprdt=128\|16` | z ADT | rozmiar wpisu PRDT |
| `ufsprdtx=16\|0` | z ADT | dodatek do długości PRDT |
| `ufsprdt_detect=0` | 1 | pomija autodetekcję formatu PRDT |
| `cpus=N` | wszystkie z ADT | liczba rdzeni |

## Podziękowania

[malthiscode/ios-b1lte](https://github.com/malthiscode/ios-b1lte) (BSD-2-Clause):
zmierzone na S10 banki RAM, partycje i dotyk oraz potwierdzenie, że CPU_ON
`0xC4000003` z wejściem poniżej 4 GiB uruchamia wszystkie 8 rdzeni (identyfikatory
0-5, 0x100, 0x101). Ich port idzie przez UEFI i iOS 26; ten używa S-Boota i iOS 16.
