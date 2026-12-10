"""
Builds the VRChat Creator Companion (VPM) listing for the Unity package in unity/, as a folder for GitHub Pages:
index.json, the Add to VCC page, and one zip per version. The repo makes no release pages, so the zips live on
Pages too. Versions already published are downloaded from the live site and kept byte for byte, so their
hashes never change and VCC can still install them.

usage: build_listing.py <out dir>   (env REPO=owner/name)
"""
import hashlib
import json
import os
import sys
import urllib.request
import zipfile

root = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
package_dir = os.path.join(root, "unity")
out_dir = sys.argv[1]
owner, name = os.environ["REPO"].split("/")
pages_url = f"https://{owner.lower()}.github.io/{name}"

with open(os.path.join(package_dir, "package.json"), encoding="utf-8") as f:
    manifest = json.load(f)
package, version = manifest["name"], manifest["version"]
os.makedirs(out_dir, exist_ok=True)


def fetch(url):
    try:
        with urllib.request.urlopen(url, timeout=60) as r:
            return r.read()
    except Exception as e:  # first publish, or the site is down: start fresh
        print(f"Could not fetch {url}: {e}")
        return None


versions = {}
live = fetch(f"{pages_url}/index.json")
if live:
    old = json.loads(live).get("packages", {}).get(package, {}).get("versions", {})
    for v, entry in old.items():
        data = fetch(entry["url"])
        if data is None or hashlib.sha256(data).hexdigest() != entry.get("zipSHA256"):
            print(f"Dropping {v}: its zip is missing or changed")
            continue
        with open(os.path.join(out_dir, os.path.basename(entry["url"])), "wb") as f:
            f.write(data)
        versions[v] = entry

if version not in versions:
    zip_name = f"{package}-{version}.zip"
    zip_path = os.path.join(out_dir, zip_name)
    with zipfile.ZipFile(zip_path, "w", zipfile.ZIP_DEFLATED) as z:
        for dirpath, dirnames, filenames in os.walk(package_dir):
            dirnames.sort()
            for fn in sorted(filenames):
                full = os.path.join(dirpath, fn)
                z.write(full, os.path.relpath(full, package_dir))
    with open(zip_path, "rb") as f:
        data = f.read()
    entry = dict(manifest)
    entry["url"] = f"{pages_url}/{zip_name}"
    entry["zipSHA256"] = hashlib.sha256(data).hexdigest()
    versions[version] = entry
    print(f"Added {package} {version}")

listing = {
    "name": "Mobile Avi Creator",
    "id": f"com.{owner.lower()}.{name.lower()}.vpm",
    "url": f"{pages_url}/index.json",
    "author": owner,
    "packages": {package: {"versions": versions}},
}
with open(os.path.join(out_dir, "index.json"), "w", encoding="utf-8") as f:
    json.dump(listing, f, indent=2)

vcc_link = "vcc://vpm/addRepo?url=" + listing["url"]
html = f"""<!doctype html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">
<title>Mobile Avi Creator</title>
<style>
body{{margin:0;min-height:100vh;display:flex;flex-direction:column;align-items:center;justify-content:center;gap:16px;
background:#000;color:#fff;font-family:system-ui,sans-serif}}
h1{{font-size:22px;font-weight:600;margin:0}}
a{{display:inline-block;background:#fff;color:#000;padding:14px 22px;border-radius:12px;text-decoration:none;font-weight:600}}
code{{color:#888;font-size:13px;word-break:break-all;padding:0 16px;text-align:center}}
</style></head><body>
<h1>Mobile Avi Creator</h1>
<a href="{vcc_link}">Add to VCC</a>
<code>{listing['url']}</code>
</body></html>"""
with open(os.path.join(out_dir, "index.html"), "w", encoding="utf-8") as f:
    f.write(html)
print(f"Listed {len(versions)} versions")
