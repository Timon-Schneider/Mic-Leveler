"""Writes THIRD_PARTY_NOTICES.md: the licences of the third-party code that ends up
in the Mic Leveler binaries.

All of it is vendored inside JUCE. Versions and copyright lines come from JUCE's
SPDX bill of materials (JUCE.spdx.json), the licence texts from the files next
to each vendored library. Run it again after updating JUCE:

    python tools/make_third_party_notices.py [path/to/JUCE]

Mic Leveler - automatic gain control for spoken word
Copyright (C) 2026 the Mic Leveler authors
SPDX-License-Identifier: AGPL-3.0-only
"""

import json
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
JUCE = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "external", "JUCE")

# (SPDX package name, licence file relative to JUCE, where it is used)
# Only what the plugin and app binaries contain: the codecs and image formats
# that are switched off in CMakeLists.txt are not listed.
COMPONENTS = [
    ("VST3 SDK", "modules/juce_audio_processors_headless/format_types/VST3_SDK/LICENSE.txt", "VST3 plugin"),
    ("AudioUnitSDK", "modules/juce_audio_plugin_client/AU/AudioUnitSDK/LICENSE.txt", "Audio Unit (macOS)"),
    ("zlib", "modules/juce_core/zip/zlib/LICENSE", "all"),
    ("HarfBuzz", "modules/juce_graphics/fonts/harfbuzz/COPYING", "all (text rendering)"),
    ("SheenBidi", "modules/juce_graphics/unicode/sheenbidi/LICENSE", "all (text rendering)"),
    ("LunaSVG", "modules/juce_graphics/drawables/lunasvg/LICENSE", "all (graphics)"),
    ("PlutoVG", "modules/juce_graphics/drawables/lunasvg/plutovg/LICENSE", "all (graphics)"),
    ("libpng", "modules/juce_graphics/image_formats/pnglib/LICENSE", "all (graphics)"),
    ("jpeglib", "modules/juce_graphics/image_formats/jpglib/README", "all (graphics)"),
    ("pslextensions", None, "VST3 plugin (header files)"),
]


def licence_text(path, name):
    with open(os.path.join(JUCE, path), encoding="utf-8", errors="replace") as f:
        text = f.read()
    if name == "jpeglib":
        # the IJG terms are the LEGAL ISSUES section of the README
        m = re.search(r"LEGAL ISSUES\n=+\n(.*?)\n\n\n", text, re.S)
        text = m.group(1) if m else text
    return text.strip("\n")


def main():
    with open(os.path.join(JUCE, "JUCE.spdx.json"), encoding="utf-8") as f:
        spdx = {p["name"]: p for p in json.load(f)["packages"]}

    juce = spdx["JUCE"]
    out = [
        "# Third-party notices",
        "",
        "Mic Leveler is licensed under the GNU Affero General Public License v3.0 (see `LICENSE`).",
        "",
        f"It is built on [JUCE](https://juce.com) {juce.get('versionInfo', '')}, which is used under the same licence",
        f"(JUCE: `{juce['licenseConcluded']}`). The plugin and app binaries also contain the",
        "following third-party code, which comes with JUCE:",
        "",
        "| Component | Version | Licence | Used in |",
        "|---|---|---|---|",
    ]
    for name, _, used in COMPONENTS:
        p = spdx[name]
        version = p.get("versionInfo", "")
        version = "" if version == "NOASSERTION" else version[:12]
        out.append(f"| {name} | {version} | {p['licenseConcluded']} | {used} |")

    out += [
        "",
        "This software is based in part on the work of the Independent JPEG Group.",
        "",
        "VST is a registered trademark of Steinberg Media Technologies GmbH.",
        "Audio Unit is a trademark of Apple Inc.",
    ]

    for name, path, _ in COMPONENTS:
        p = spdx[name]
        out += ["", f"## {name}", ""]
        url = p.get("downloadLocation", "")
        if url and url != "NOASSERTION":
            out.append(f"<{url}>")
            out.append("")
        copyright_text = p.get("copyrightText", "")
        if copyright_text and copyright_text != "NOASSERTION":
            out.append(copyright_text.replace("\n", "  \n"))
            out.append("")
        if path is None:
            out.append(f"Licence: {p['licenseConcluded']}. No notice is required.")
        else:
            out += ["```text", licence_text(path, name), "```"]

    target = os.path.join(ROOT, "THIRD_PARTY_NOTICES.md")
    with open(target, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(out) + "\n")
    print(f"wrote {target}")


if __name__ == "__main__":
    main()
