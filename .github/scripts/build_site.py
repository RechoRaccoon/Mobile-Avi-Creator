"""
Builds the GitHub Pages site: the page with both links, the APK, and the VRChat Creator Companion (VPM) listing with one zip
per plugin version. Versions already published are fetched from the live site and kept byte for byte, so their hashes hold.

usage: build_site.py <apk> <out dir>   (env REPO=owner/name, VERSION=app version)
"""
import hashlib, json, os, shutil, sys, urllib.request, zipfile

root = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
package_dir = os.path.join(root, "unity")
apk, out = sys.argv[1:3]
owner, repo = os.environ["REPO"].split("/")
site = f"https://{owner.lower()}.github.io/{repo}"
os.makedirs(out, exist_ok=True)
shutil.copy(apk, os.path.join(out, "AviCreator.apk"))

manifest = json.load(open(os.path.join(package_dir, "package.json"), encoding="utf-8"))
package, version = manifest["name"], manifest["version"]


def fetch(url):
    try:
        with urllib.request.urlopen(url, timeout=60) as r:
            return r.read()
    except Exception as e:  # first publish, or the site is down
        print(f"Could not fetch {url}: {e}")


versions = {}
live = json.loads(fetch(site + "/index.json") or "{}").get("packages", {}).get(package, {}).get("versions", {})
for v, entry in live.items():
    if v.startswith("0."):  # the plugin before the rewrite; its files don't work with this app
        continue
    data = fetch(entry["url"])
    if data is None or hashlib.sha256(data).hexdigest() != entry.get("zipSHA256"):
        print(f"Dropping {v}: its zip is missing or changed")
        continue
    open(os.path.join(out, os.path.basename(entry["url"])), "wb").write(data)
    versions[v] = entry

if version not in versions:
    name = f"{package}-{version}.zip"
    with zipfile.ZipFile(os.path.join(out, name), "w", zipfile.ZIP_DEFLATED) as z:
        for d, dirs, files in os.walk(package_dir):
            dirs.sort()
            for f in sorted(files):
                z.write(os.path.join(d, f), os.path.relpath(os.path.join(d, f), package_dir))
    data = open(os.path.join(out, name), "rb").read()
    versions[version] = {**manifest, "url": f"{site}/{name}", "zipSHA256": hashlib.sha256(data).hexdigest()}
    print(f"Added {package} {version}")

listing = {"name": "Avi Creator", "id": f"com.{owner.lower()}.{repo.lower()}.vpm", "url": f"{site}/index.json", "author": owner,
           "packages": {package: {"versions": versions}}}
json.dump(listing, open(os.path.join(out, "index.json"), "w", encoding="utf-8"), indent=2)

html = f"""<!doctype html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>Avi Creator</title>
<style>*{{box-sizing:border-box}}body{{margin:0;min-height:100vh;display:grid;place-content:center;gap:1px;background:#000;color:#fff;font:15px system-ui,sans-serif}}
h1{{font-size:20px;margin:0 0 20px}}a{{display:flex;justify-content:space-between;gap:40px;min-width:min(320px,90vw);background:#fff;color:#000;padding:18px;text-decoration:none;font-weight:600}}
a+a{{background:#000;color:#fff;border:1px solid #fff}}small{{font-weight:400;opacity:.6}}</style></head><body><h1>Avi Creator</h1>
<a href="AviCreator.apk" download>Android app<small>{os.environ['VERSION']}</small></a>
<a href="vcc://vpm/addRepo?url={listing['url']}">Add to VCC<small>{version}</small></a>
</body></html>"""
open(os.path.join(out, "index.html"), "w", encoding="utf-8").write(html)
