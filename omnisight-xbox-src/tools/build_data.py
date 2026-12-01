#!/usr/bin/env python3
"""Build the Xbox client's static data packs from the web client's bundled datasets.

    python3 tools/build_data.py [path/to/omnisight-web-src]

Writes tab-separated files to assets/data/. TSV keeps the console-side loader
trivial (no JSON DOM for 40,000 rows at start-up) and the files diff cleanly.
Tabs and newlines inside values are replaced with spaces.
"""
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
WEB = sys.argv[1] if len(sys.argv) > 1 else os.path.join(HERE, "..", "..", "omnisight-web-src")
SRC = os.path.join(WEB, "src", "data", "local_data")
OUT = os.path.join(HERE, "..", "assets", "data")


def clean(value):
    return " ".join(str(value if value is not None else "").replace("\t", " ").split())


def write(name, header, rows):
    path = os.path.join(OUT, name)
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write("#" + "\t".join(header) + "\n")
        for row in rows:
            f.write("\t".join(clean(v) for v in row) + "\n")
    print(f"{name}: {len(rows)} rows")


def centroid(geometry):
    """Mean of the outer ring's vertices: ample for placing a map symbol."""
    kind, coords = geometry["type"], geometry["coordinates"]
    if kind == "Point":
        return coords[1], coords[0]
    if kind == "LineString":
        ring = coords
    elif kind == "Polygon":
        ring = coords[0]
    elif kind == "MultiPolygon":
        ring = coords[0][0]
    elif kind == "MultiLineString":
        ring = coords[0]
    else:
        return None
    lat = sum(p[1] for p in ring) / len(ring)
    lon = sum(p[0] for p in ring) / len(ring)
    return lat, lon


def features(path):
    with open(path, encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if line:
                yield json.loads(line)


def main():
    os.makedirs(OUT, exist_ok=True)

    with open(os.path.join(SRC, "wikidata_cities", "cities.json"), encoding="utf-8") as f:
        cities = json.load(f)
    write("cities.tsv", ["name", "lat", "lon", "population", "country"],
          [[r[0], f"{r[1]:.3f}", f"{r[2]:.3f}", int(r[3]), r[4]] for r in cities["rows"]])

    with open(os.path.join(SRC, "ourairports", "airports.json"), encoding="utf-8") as f:
        airports = json.load(f)
    rows = []
    for r in airports["rows"]:
        ident, iata, name, lat, lon, size, city, country, elevation = r[:9]
        rows.append([ident, iata, name, f"{lat:.4f}", f"{lon:.4f}", size, city, country,
                     "" if elevation is None else int(elevation)])
    write("airports.tsv", ["ident", "iata", "name", "lat", "lon", "size", "city", "country", "elevationFt"], rows)

    rows = []
    for feature in features(os.path.join(SRC, "datacenters", "datacenters.geojsonl")):
        at = centroid(feature["geometry"])
        if not at:
            continue
        tags = feature.get("properties", {}).get("tags", {})
        name = tags.get("name") or tags.get("operator") or "Datacenter"
        rows.append([name, f"{at[0]:.5f}", f"{at[1]:.5f}", tags.get("operator", "")])
    write("datacenters.tsv", ["name", "lat", "lon", "operator"], rows)

    rows = []
    for feature in features(os.path.join(SRC, "dams", "dams.geojsonl")):
        at = centroid(feature["geometry"])
        if not at:
            continue
        tags = feature.get("properties", {}).get("tags", {})
        name = tags.get("name:en") or tags.get("name") or "Dam"
        rows.append([name, f"{at[0]:.5f}", f"{at[1]:.5f}", tags.get("operator", ""), tags.get("height", "")])
    write("dams.tsv", ["name", "lat", "lon", "operator", "heightM"], rows)


if __name__ == "__main__":
    main()
