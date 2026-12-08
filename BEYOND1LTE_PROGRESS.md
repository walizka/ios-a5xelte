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
