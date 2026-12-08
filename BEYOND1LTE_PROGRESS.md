# BEYOND1LTE (Galaxy S10 SM-G973F, Exynos 9820): postęp

Instrukcja: `docs/beyond1lte-bringup.md`. Każdy nowy dowód z telefonu wpisuj tu,
z datą, buildem CI i zdjęciem ekranu. Oddzielaj: build OK / loader na ekranie /
log jądra / zachowanie iOS.

## 2026-12-08: port złożony, niesprawdzony na urządzeniu

Zrobione (host):
- `xnu/patches/0400-beyond1lte-board.patch`: config BEYOND1LTE na bazie HEROLTE.
  Cała seria (269 patchy) nakłada się czysto na xnu-8796.141.3. Kompilacja XNU
  tylko w CI (macOS runner); lokalnie nie da się jej zbudować.
- `shim/beyond1lte`: `probe.Image` i `xnu_boot.Image` budują się z `-Werror`.
  Loader w QEMU (virt, RAM z pliku rzadkiego): EL2→EL1, FDT, sprawdzenie okna
  0x880000000-0xa00000000, `boot_args` physBase 0x900000000, skok z MMU off: OK.
- `tools/mkadt_beyond1lte.py`: ADT 10544 B bez donora.
- `tools/beyond1lte-pack-boot.py`: test na syntetycznym boot.img v1: OK.
- SMP: ten sam CPU_ON 0xC4000003 + trampolina poniżej 4 GiB co w ios-b1lte
  (tam 8 rdzeni działa, build 0085); identyfikatory 0-5, 0x100, 0x101 zgodne.
- TCR IPS 40/42 bity: RAM 0x900000000 adresowalny.

Niewiadome, do sprawdzenia na telefonie (w tej kolejności):
1. Czy S-Boot S10 startuje raw arm64 Image z naszego boot.img (probe).
2. EL przy wejściu, wolne 0x8fffe000-0x90000000 i okno RAM (probe).
3. Czy konsola XNU pojawia się na 0xca000000 (DECON zostaje z S-Boota).
4. Format PRDT UFS (autodetekcja, wynik w logu "PRDT").
5. Czy CPU_ON z trampoliną 0x8fffe000 budzi rdzenie (`cpus=8`).

Brak: GPU (Mali-G76), dotyk sec_ts, Wi-Fi, bateria, dźwięk, modem.

## 2026-12-08: pierwszy build CI i XNU w QEMU

- CI run 48062909864 (fork, gałąź `beyond1lte`, macos-15-intel): build OK za
  pierwszym razem, `kernel.development.beyond1lte` (17,4 MB), sprawdzony LSE.
- QEMU virt (`secure=on,virtualization=on,gic-version=2`, `-smp 2`, 40G RAM z
  pliku rzadkiego), loader `xnu_boot` + prawdziwy payload: loader przechodzi
  wszystkie sprawdzenia (status 5), skok do XNU, MMU włączone. XNU dochodzi do
  montowania roota: VM, IOKit, platform expert, AppleCLCD 1440x3040 na
  0xca000000, HID, AMFI, HFS, sieć, `BEYOND1LTE KEYS`, `HEROLTE UFS` (QEMU nie
  ma UFS, więc dalej nie idzie). Test-ADT z GIC QEMU (0x08000000), tylko do QEMU.
- Wnioski z QEMU:
  - **Bez `vm_compression_limit=98304` panic w `kmem_range_init`**
    (kompresor 16x RAM, jak na S7). Dodane do zalecanej linii poleceń.
  - Bez rozszerzeń bezpieczeństwa GIC (`secure=off`) żadne IRQ nie dochodzi:
    kod włącza tylko bit 0 GICC_CTLR, czyli Group 1 w widoku non-secure.
    Na telefonie jądro działa non-secure, więc tak jest dobrze.
  - 30 s przerwy przed `clock_initialize_calendar`: czekanie na IORTC (brak
    sterownika RTC), tak samo jak na S7. Nieszkodliwe.
- Przegląd: na BEYOND1LTE nie startuje żaden sterownik S7 piszący do stałych
  adresów (Wi-Fi PCIe, DVFS/heropower, audio, wibracja, PMIC/APM, dotyk, GPU,
  ładowarka, DECON/VGR). `herolte_wifi_early` to tylko programowy `en0`.

## 2026-12-08: pierwszy boot na S10 (SM-G973F, Evolution X 16, BL G973FXXSGHWC2)

- Szablon nagłówka: `boot.img` z oficjalnego zipa Evolution X 16 11.11
  (20260917), header v1, page 2048, kernel_addr 0x10008000, ramdisk 0x11000000,
  tags 0x10000100, brak sekcji DTB (DTB w partycji `dtb`). Prawdziwy DTB ma RAM
  0x80000000, 0x880000000, 0x900000000 (+2 GiB każdy); okno XNU nie jest w
  reserved-memory. UFS w DTB: HCI 0x13d60000, vendor 0x13d61100, unipro
  0x13d50000, ufsp 0x13d70000, phy 0x13d64000, `dma-coherent`.
- Zapis tylko BOOT (heimdall, PIT id 15), potem RECOVERY = TWRP 3.7.0_9-1 na
  prośbę użytkownika. vbmeta ma VERIFICATION_DISABLED, S-Boot: "orange",
  `Starting kernel...` z naszym obrazem (kernel size 0x1024800).
- **XNU przechodzi cały start na telefonie** i kończy się panikiem:
  `IOFindBSDRoot: HEROLTE UFS root ufsroot0 unavailable: 5` (EIO z
  `herolte_ufs_init`), czyli UFS nie wstał. Linie konsoli nad panikiem są
  zakryte, a herolog nie zapisał się (log startuje dopiero po udanym init UFS).
- Log S-Boota (`/proc/last_kmsg` w TWRP) pokazuje tylko ręczne restarty
  (reset reason M, klawisze), żadnego watchdoga ani samoczynnego resetu.
- W TWRP partycje są w `/dev/block/platform/13d60000.ufs/by-name/` (brak
  `/dev/block/by-name`). Brak `/dev/mem`.
- Następny krok: patch 0401 wkłada ostatnie komunikaty UFS i rejestry hosta do
  treści paniki.

## 2026-12-09: diagnoza UFS (patch 0401) i poprawka SMU (0402)

- Treść paniki z 0401: TEST UNIT READY przechodzi, każdy READ(10) kończy się
  `ocs 0xf upiu 0x0 resp 0x0`, wszystkie formaty PRDT "wrong", na końcu
  `cap 0x1383ff1f hcs 0x10f hce 0x1 utrlba 0x9:03710000 rsr 0x0` (host sam
  zdjął run-stop), DMA na 0x903710000.
- Linux 9820 (Lineage `ufshcd.c`): wpisy PRDT co 128 B, długość = n*16+16,
  czyli tak jak w ADT. Różnica: `exynos_fmp_sec_cfg` wywołuje SMC
  0xC2001810 (FMP_SECURITY, 0, fmp-id 0, desc type 3) i SMC 0xC2001850
  (SMU_INIT, smu-id 0) przed użyciem hosta. 0402 robi to samo (raz, przed
  pierwszym poleceniem; `ufssmu=0` wyłącza).

## 2026-12-09: UFS działa (0402), root iOS 16.7.16 na userdata, launchd startuje

- Z 0402: `smc FMP_SECURITY 0x0 SMU_INIT 0x0`, PRDT 128/+16 "good", GPT S10
  (34 partycje, `userdata` p34 4509952+26726139, 104398 MiB) czytany, herolog
  działa (`ufsrw=1`).
- Root: workflow `ios-root` w prywatnym repo (iPhone10,3 16.7.16, 20 GiB HFSX),
  wgrany `herolte-flash-root.py` przez TWRP (`HERO_USERDATA=/dev/block/
  platform/13d60000.ufs/by-name/userdata`), sygnatura `HX` na LBA 2.
- Boot z ADT z drzewem d22ap: `hfs: mounted IOSROOT`, `load_init_program
  /sbin/launchd`, `exec launchd`, potem launchd ~100% CPU bez żadnego
  komunikatu dyld/libignition; sampler pokazuje tylko nagłówek (`slide 0x0
  mh 0x1012dc000`), żadnego wątku z 64-bitowym stanem użytkownika.
- 0403: liczniki wyjątków użytkownika po klasie + stan wątków w samplerze.
