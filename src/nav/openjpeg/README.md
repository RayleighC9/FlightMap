# FlightMap GRIB2 JPEG 2000 decoder

This C++17 implementation decodes the raw JPEG 2000 streams in the X-Plane
turbulence and cumulonimbus grids. It uses the MQ state transitions and
decoding rules from OpenJPEG 2.5.4. Keep `LICENSE.md` and `NOTICES.txt`
with the source. The package target copies both to `FlightMap/licenses/`.

## Interface

Call `flightmap::j2k::decode` with the bytes from GRIB2 section 7 and the
dimensions from section 3. It returns row-major integers. The caller in
`src/bridge/ChartFields.h` applies the reference value and scale factors from
template 5.40. On unsupported input or a failed bounds check, the function
returns false and leaves the caller's sample vector unchanged.

## Supported input

- One unsigned component, 1–16 bits, unit sampling, zero image and tile origins,
  at most 2,000,000 samples.
- One complete layer in LRCP or RLCP order. Tile parts appear in raster order,
  one per tile, with a known length and aligned precinct boundaries.
- Standard MQ coding with default code-block style. Packet headers are inline.
- Reversible 5/3 transform with up to eight decomposition levels and no
  quantization. Only full-resolution, lossless reconstruction is supported.

`J2kDecoder.cpp` handles markers, packets, tag trees, inverse transforms and
tile placement. `CodeBlock.cpp` handles MQ decisions and the three bit-plane
passes. The decoder has no encoder, JP2 box parser, colour conversion, thread
pool, image file API or external codec dependency.

## Regression test

Configure with `BUILD_DESKTOP_TEST=ON`, build `flightmap_j2k_test`, then run
`ctest --test-dir build_vs -C Release -R grib2_jpeg2000 --output-on-failure`.
The embedded fixture is a lossless two-tile integer pattern generated with
OpenJPEG 2.5.4. Tests cover exact samples, truncated streams, wrong dimensions
and unsupported headers. No simulator or weather download is needed.
