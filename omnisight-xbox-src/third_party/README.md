# Third-party code and assets

| Path | What | Licence | Notes |
| --- | --- | --- | --- |
| `third_party/stb/stb_image.h` | JPEG / PNG decoding (imagery tiles) | Public domain or MIT (`stb/LICENSE`) | Unmodified. Built with `STBI_ONLY_JPEG`, `STBI_ONLY_PNG`. |
| `third_party/stb/stb_truetype.h` | Font rasterisation for the UI atlas | Public domain or MIT | Unmodified. |
| `third_party/stb/stb_image_write.h` | PNG output in the test tools only | Public domain or MIT | Not built into the title. |
| `third_party/sgp4/SGP4.c`, `SGP4.h` | SGP4 / SDP4 orbit propagation (Vallado's reference code, C port by aholinch) | Unlicense (`sgp4/LICENSE`) | Unmodified. The repository's `TLE.c` parser was not taken: it assumes a 64-bit `long` (false on Windows and Xbox) and reads an uninitialised byte. `omni_sgp4_shim.c` is ours. |
| `assets/fonts/JetBrainsMono-*.ttf` | UI typeface | SIL Open Font License 1.1 (`assets/fonts/OFL.txt`) | Unmodified. |
| `assets/data/cities.tsv` | City names, positions, populations | CC0 1.0 (Wikidata) | Built by `tools/build_data.py` from the web client's pack. |
| `assets/data/airports.tsv` | Airports | Public domain (OurAirports) | Same. |
| `assets/data/datacenters.tsv`, `dams.tsv` | Infrastructure | ODbL 1.0 (© OpenStreetMap contributors) | Same. Attribution is shown in the app (HUD and About). |
| `tests/fixtures/tle/*.tle` | Orbital elements used as test input | Published by CelesTrak from U.S. Space Force data | Test input only. |

Nothing here is fetched at build time: the build works offline.
