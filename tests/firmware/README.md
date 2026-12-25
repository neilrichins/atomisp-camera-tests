# ISP2400 firmware metadata check

Run this with Node.js and a local copy of `shisp_2400b0_v21.bin` from the [Linux firmware repository](https://gitlab.com/kernel-firmware/linux-firmware/-/blob/main/intel/ipu/shisp_2400b0_v21.bin). This check opens the file and prints metadata as JavaScript Object Notation (JSON). It runs without a camera or administrator privileges.

```sh
node tests/firmware/check-isp2400.mjs /path/to/shisp_2400b0_v21.bin
```

The check is specific to release `irci_stable_candrpv_0415_20150423_1753`. It reads the 72-byte file header and 47 descriptors using the layout verified against the Linux 6.1 x86-64 ISP2400 driver. It checks payload and section bounds, padding, and the alignment and bounds of the scalar processor's startup data. It reports file offsets and scalar processor addresses in decimal. The validation covers layout. Use a trusted firmware source.

On the checked image, the scalar processor payload is 230,136 bytes. Its startup configuration is at data memory (DMEM) offset `0x62b0` and its software state word is at `0x62ac`. These offsets lie within the 32 KiB scalar processor window at `0x300000` through `0x307fff`. The 16 KiB constant in the Linux common scalar processor header differs from the Bay Trail register map. [Intel datasheet, volume 2, table 15 and sections 3.7.904–905](https://www.intel.com/content/dam/www/public/us/en/documents/datasheets/atom-z36xxx-z37xxx-datasheet-vol-2-329518.pdf#page=772)

The Linux driver places the payload in system memory mapped into the image signal processor (ISP), sets the instruction-cache base, and writes a six-word startup configuration into DMEM before issuing the start command. A hardware test must establish that mapping and track the software state word to confirm execution. [Linux scalar processor startup code](https://github.com/torvalds/linux/blob/v6.1/drivers/staging/media/atomisp/pci/runtime/spctrl/src/spctrl.c)
