# V4 upstream split

Base: 7226e0b on w1-v3i. Startup gate defect is Z6III adapter code, not upstream Fenestra core.

Patch candidates

* 7aac47e generic ID-keyed switch table and safe-mode interface.
* 752d5fd manifest switch metadata emission.
* 8c09b1f, 29d3112, 5e94966 Z63-specific gated startup, safe mode, and BOOTDIAG.
* b795757, 23b0394 V4 architecture and boundaries.

Evidence

src/platform/z63_c201/activation.c contains start_inventory, nvm_guard_latched, and fx_z63_port_admits_modules. Its parent of 7226e0b already had the defective r == FX_OK latch condition. core/extension_gate and adapters/fenestra are reusable layers.

Verification

No Python, Clang, GCC, or QEMU executable is available, so host tests and QEMU cold boot were not run. No package, push, physical card, E: drive, camera, Flash, NOR, NAND, or NVM was touched.

