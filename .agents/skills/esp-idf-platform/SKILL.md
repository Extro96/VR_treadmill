---
name: esp-idf-platform
description: Apply ESP32 and ESP-IDF platform constraints to firmware work.
---

# Esp Idf Platform

Match the board revision, IDF target and toolchain with the hardware contract. Check internal RAM, PSRAM, DMA-capable allocation, IRAM/DRAM during cache-disabled paths, per-core FreeRTOS load, task stack high-water units, and interrupt/watchdog behavior. Check strapping, input-only or reserved pins, voltage levels and safe startup states against board documentation. Match map/ELF and sdkconfig to the tested image. Keep the approved partition table and NVS outside development writes.
