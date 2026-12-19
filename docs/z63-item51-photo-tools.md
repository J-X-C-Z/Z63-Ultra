# Item 51 photo tools: SDR HEIF, still crops, RAW uncropped

Status: host-tested menu/state slice plus gated RAW-uncropped NEF metadata
hooks and pure wide-crop geometry.  No physical-camera, encoder, live-view,
AF/touch, playback or external-viewer validation has been run.

## Native placement and gating

The feature is registered in `extension_gate` as `photo_tools` (provider
`camera.photo.tools`, no Setup row).  Both the Fenestra master switch and the
gate must allow it; otherwise `fx_z63_menu_page()` returns the unmodified group
2 pages 43 / 44 / 45 and hides page `0x7007`.

When active:

- Photo shooting > Tone mode (page 45) labels the SDR row `SDR-J` or `SDR-H`
  and opens a Fenestra child page `0x7007` with JPEG / HEIF choices.  Choosing
  either writes stock tone key `0x07000593 = 0` (SDR) and records the HEIF
  preference in Port state.
- Photo shooting > Image area (page 43) gains a `RAW 不裁切` / `關閉·開啟`
  toggle row backed by Port state.  No stock setting is changed by that toggle.
- Choose image area (page 44) keeps the stock five-row page unchanged and
  never writes the non-stock values `2`, `3`, or `6` to `0x07000501`.  Those
  retired values return `FX_CAPABILITY`; only stock areas `0, 1, 4, 8` are
  writable.  Persisted non-stock values are normalized back to the last stock
  area (FX by default) on arm, page sync, and rollback.

All selections are refused while recording, when the feature gate is off, or
when the runtime preimage words fail.  In high-speed release modes (stock key
`0x2026 > 2`) retired crops, HEIF and RAW uncropped are refused while the
stock FX/DX/1:1/16:9 rows and SDR/JPEG choice keep their stock behavior.
A failed write/read-back restores the previous image-area value.  Turning the
master switch off runs the feature rollback: it restores the last stock image
area (FX if unknown), clears `sdr_heif` and `raw_uncropped`, and returns every
photo page to the stock implementation.

## RAW uncropped and wide-crop boundary

- `photo_raw.c` reports a full-FX `6048x4032` NEF frame while the compressed
  image keeps the selected stock crop when the gate, ordinary photo mode and
  `raw_uncropped` toggle allow it.  The same state refuses recording and
  high-speed release modes and otherwise returns identical NEF/compressed
  rectangles.
- `photo_nef_writer.c` wraps the three stock NEF metadata writers
  (`0x4071d868` MakerNote 0x0045, `0x4071b0c0` NEFInfo 0x000B with
  CRC-16/CCITT-FALSE, `0x40718c3c` embedded XMP).  Each wrapper calls the
  stock writer through its displaced-instruction stub first and only patches
  the emitted record when RAW uncropped is admitted.  Stock-only crops never
  produce a `crs:Crop*` XMP packet, so the XMP writer sidecar path stays
  fail-closed until a custom crop can be selected.
- `photo_crop.c` and `xmp_meta_core.c` are pure host-tested geometry and XMP
  helpers ported from the earlier wide-crop package.  They compute the
  planned 4:3 (`5376x4032`), 2.39:1 (`6048x2528`), 65:24 (`6048x2232`) and
  stock rectangles, but retired ImageFrame values `2/3/6` remain rejected.
  The legacy still-size-query and photo AF/touch mapping routes are not
  installed because they would only serve those retired values; route B true
  crop remains fail-closed.
- Provenance: adapted from `J-X-C-Z` internal wide-crop package
  (`bluegill` commit `27c5691`, integrated as `570e04b`, author `J-X-C-Z`)
  onto baseline `cc35389`; project license CC-BY-NC-SA-4.0 as recorded in
  `PUBLICATION.json`, with no third-party code added.

## Preimages

Every page, descriptor, callback table, row/event table, handler table and
native helper used by this slice is pinned in `host/z63_item51_preimages.py`.
The three page templates at `0x452f*` are outside stage-6's mapped image and
are host-verified + deferred (`flags = 0x3`); mapped descriptors, tables and
code are hashed before Port install.  Because later routes patch some pinned
windows, runtime checks validate only the exact unmodified setting/UI entry
words; the full SHA-256 table remains the install-time commit gate.  The test
disassembly also verifies the stock image-area and tone callbacks write the
expected keys/values.

## Still open

- The C2.01 sensor-window, JPEG/HEIF size, crop-edge, preview, AF and touch
  geometry for 4:3, 2.39:1 and 65:24 has not been wired.  The three values
  remain fail-closed and are never written to the stock setting; route B
  true crop lands separately.
- SDR HEIF is a format preference in Port state; the HEIF encoder/file-route
  and its metadata ordering/colour tags are not changed here.
- RAW uncropped changes only the host-tested NEF frame/metadata hooks for
  stock crops; physical NEF payload size, XMP sidecars for custom crops and
  NX Studio/external-viewer output remain unverified.
- The i-menu picker and Fn image-area strip are separate stock pages and are
  not projected in this slice.
