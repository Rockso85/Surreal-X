"""Minimal Xbox Device Portal client (anonymous, self-signed TLS).

Usage:
  python uwp/portal.py packages [filter]
  python uwp/portal.py ls   <packagefullname> [path]
  python uwp/portal.py get  <packagefullname> <path> [outfile]
  python uwp/portal.py launch <packagefullname> <appid>

Set SURREAL_XBOX_HOST to the console's IP address before running.
"""

import json
import os
import ssl
import sys
import urllib.parse
import urllib.request

HOST = os.environ.get("SURREAL_XBOX_HOST")
if not HOST:
    raise SystemExit("SURREAL_XBOX_HOST is not set: set it to the console's IP address")
BASE = "https://%s:11443" % HOST

CTX = ssl.create_default_context()
CTX.check_hostname = False
CTX.verify_mode = ssl.CERT_NONE


def _get(urlpath, **params):
    url = BASE + urlpath
    if params:
        url += "?" + urllib.parse.urlencode(params)
    req = urllib.request.Request(url)
    with urllib.request.urlopen(req, context=CTX, timeout=120) as resp:
        return resp.read()


def packages():
    return json.loads(_get("/api/appx/packagemanager/packages")).get("InstalledPackages", [])


def ls(pfn, path=""):
    params = {"knownfolderid": "LocalAppData", "packagefullname": pfn}
    if path:
        params["path"] = path
    return json.loads(_get("/api/filesystem/apps/folders", **params))


def read_file(pfn, path):
    return _get(
        "/api/filesystem/apps/file",
        knownfolderid="LocalAppData",
        packagefullname=pfn,
        filename=path,
    )


def main(argv):
    cmd = argv[1] if len(argv) > 1 else "packages"
    try:
        if cmd == "packages":
            filt = (argv[2] if len(argv) > 2 else "").lower()
            for p in packages():
                if filt in str(p.get("Name", "")).lower():
                    print(p.get("PackageFullName"), "|", p.get("Version"), "|", p.get("PackageOrigin"))
        elif cmd == "ls":
            print(json.dumps(ls(argv[2], argv[3] if len(argv) > 3 else ""), indent=2))
        elif cmd == "get":
            data = read_file(argv[2], argv[3])
            if len(argv) > 4:
                with open(argv[4], "wb") as f:
                    f.write(data)
                print("wrote %s (%d bytes)" % (argv[4], len(data)))
            else:
                sys.stdout.write(data.decode("utf-8", "replace"))
        elif cmd == "launch":
            body = urllib.parse.urlencode(
                {"appid": argv[3], "package": argv[2]}
            ).encode()
            req = urllib.request.Request(
                BASE + "/api/taskmanager/app", data=body, method="POST"
            )
            with urllib.request.urlopen(req, context=CTX, timeout=120) as resp:
                print(resp.status, resp.read().decode("utf-8", "replace"))
        else:
            print(__doc__)
            return 2
    except urllib.error.HTTPError as exc:
        print("HTTP %s on %s" % (exc.code, exc.url))
        print(exc.read().decode("utf-8", "replace"))
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
