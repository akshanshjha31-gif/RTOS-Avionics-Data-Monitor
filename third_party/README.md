# Third-party components (vendored, unmodified)

These are copies of upstream releases, trimmed to the files this project
builds, with each project's licence file kept. Nothing inside them has been
modified. Project-specific configuration lives in `firmware/Core/Config/`.

| Component | Version / tag | Upstream commit | Licence | Source |
|---|---|---|---|---|
| FreeRTOS-Kernel | V11.2.0 | 0adc196d4bd52a2d91102b525b0aafc1e14a2386 | MIT | https://github.com/FreeRTOS/FreeRTOS-Kernel |
| stm32f1xx-hal-driver | v1.1.10 | 77fbb30b7a1d02533980400083e48c559aae5a4f | BSD-3-Clause | https://github.com/STMicroelectronics/stm32f1xx-hal-driver |
| cmsis-device-f1 | v4.3.5 | 8a76309ed1250d817e9c888c4417171d2ba3ba63 | Apache-2.0 | https://github.com/STMicroelectronics/cmsis-device-f1 |
| cmsis-core | v5.9.0_20250520 | b7487de1303e2eb77c402432e368691e9dcfb5f0 | Apache-2.0 | https://github.com/STMicroelectronics/cmsis-core |
| Unity (host tests only) | v2.6.1 | cbcd08fa7de711053a3deec6339ee89cad5d2697 | MIT | https://github.com/ThrowTheSwitch/Unity |

Trimmed: FreeRTOS ports other than GCC/ARM_CM3; CMSIS-Core beyond `Include/`;
device headers other than STM32F103xB; startup files other than
`startup_stm32f103xb.s`; documentation and examples.

To upgrade a component, replace its folder with the new release, update this
table, rebuild, and re-run the unit tests.
