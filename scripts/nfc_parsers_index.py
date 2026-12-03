#!/usr/bin/env python3
"""Generate the NFC card parser index (resources/nfc/assets/parsers.idx).

Without it the app has to load every parser plugin from the SD card, one by
one, just to learn which protocol it handles. With it, reading or opening a
card only loads the parsers for that card's protocol.

Each line is "<name> <protocol> <flags>": the parser lives in
<name>_parser.fal, <protocol> is its NfcProtocol value and <flags> holds 'r'
when it has a read() and 'p' when it has a parse() ('-' for neither).

The parser sources are preprocessed with their application.fam cdefines
(their #includes stripped) so a source built several times for different
protocols, like ndef.c, is indexed once per build.

Usage: nfc_parsers_index.py [--check]
  --check: exit 1 if the checked-in index is out of date.
"""
import os, re, subprocess, sys

ROOT = os.path.dirname(os.path.abspath(__file__)) + "/.."
APP = ROOT + "/applications/main/nfc"
OUT = APP + "/resources/nfc/assets/parsers.idx"
CPP = os.environ.get("CPP", "cc")


def fam_apps():
    apps = []

    class Stub:
        def __getattr__(self, name):
            return name

    def App(**kw):
        apps.append(kw)

    env = {"App": App, "Lib": lambda **kw: kw, "FlipperAppType": Stub(), "ExtFile": lambda **kw: kw}
    exec(open(APP + "/application.fam").read(), env)
    return apps


def protocols():
    text = open(ROOT + "/lib/nfc/protocols/nfc_protocol.h").read()
    body = re.search(r"typedef enum \{(.*?)\} NfcProtocol;", text, re.S).group(1)
    body = re.sub(r"/\*.*?\*/|//[^\n]*", "", body, flags=re.S)
    names = [n.strip().split("=")[0].strip() for n in body.split(",") if n.strip()]
    return {n: i for i, n in enumerate(names) if n != "NfcProtocolNum"}


def parser_entry(app, proto_ids):
    # The plugin descriptor is in the parser's own source, listed first.
    src = app["sources"][0]
    text = open(f"{APP}/{src}").read()
    text = re.sub(r"^\s*#\s*include[^\n]*", "", text, flags=re.M)
    defs = []
    for d in app.get("cdefines", []):
        defs.append("-D%s=%s" % d if isinstance(d, tuple) else "-D" + d)
    out = subprocess.run(
        [CPP, "-E", "-P", "-x", "c", *defs, "-"],
        input=text,
        capture_output=True,
        text=True,
        check=True,
    ).stdout
    m = re.search(r"NfcSupportedCardsPlugin\s+\w+\s*=\s*\{(.*?)\};", out, re.S)
    if not m:
        sys.exit(f"{src}: no NfcSupportedCardsPlugin initializer")
    fields = dict(re.findall(r"\.(\w+)\s*=\s*([A-Za-z0-9_]+)", m.group(1)))
    proto = fields.get("protocol")
    if proto not in proto_ids:
        sys.exit(f"{app['appid']}: unknown protocol {proto}")
    flags = ""
    if fields.get("read", "NULL") != "NULL":
        flags += "r"
    if fields.get("parse", "NULL") != "NULL":
        flags += "p"
    name = app["appid"][: -len("_parser")]
    return f"{name} {proto_ids[proto]} {flags or '-'}"


def generate():
    proto_ids = protocols()
    lines = [
        parser_entry(app, proto_ids)
        for app in fam_apps()
        if app.get("appid", "").endswith("_parser")
    ]
    return "".join(line + "\n" for line in sorted(lines))


def main():
    text = generate()
    if "--check" in sys.argv:
        current = open(OUT).read() if os.path.exists(OUT) else ""
        if current != text:
            print(f"{os.path.relpath(OUT, ROOT)} is out of date; run {sys.argv[0]}")
            sys.exit(1)
        print("OK: parser index up to date")
        return
    open(OUT, "w").write(text)
    print(f"wrote {text.count(chr(10))} parsers to {os.path.relpath(OUT, ROOT)}")


if __name__ == "__main__":
    main()
