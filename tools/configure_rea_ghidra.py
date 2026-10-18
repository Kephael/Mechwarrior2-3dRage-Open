#!/usr/bin/env python3
"""Configure an existing Codex REA registration, preserving unrelated settings.

Run outside the restricted agent when ~/.codex/config.toml is mounted read-only.
Use --dry-run to review the exact diff. Requires Python 3.11+; installs nothing.
"""
import argparse
import difflib
from pathlib import Path
import re
import shutil
import tomllib


def update_section(text, section, settings):
    header = re.compile(r"(?m)^[ \t]*\[" + re.escape(section) + r"\][ \t]*(?:#[^\n]*)?$")
    match = header.search(text)
    if not match:
        text = text.rstrip() + "\n\n[" + section + "]\n"
        match = header.search(text)
    next_header = re.search(r"(?m)^[ \t]*\[", text[match.end():])
    end = match.end() + next_header.start() if next_header else len(text)
    body = text[match.end():end]
    for key, value in settings.items():
        line = key + " = " + value
        pattern = re.compile(r"(?m)^[ \t]*" + re.escape(key) + r"[ \t]*=[^\n]*$")
        if pattern.search(body):
            body = pattern.sub(lambda _: line, body, count=1)
        else:
            body = body.rstrip() + "\n" + line + "\n"
    return text[:match.end()] + "\n" + body.lstrip("\n").rstrip() + "\n\n" + text[end:]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--config", type=Path, default=Path.home() / ".codex/config.toml")
    parser.add_argument("--dry-run", action="store_true")
    args = parser.parse_args()
    config = args.config.expanduser()
    original = config.read_text()
    data = tomllib.loads(original)
    if "rea" not in data.get("mcp_servers", {}):
        raise SystemExit("Expected an existing [mcp_servers.rea] registration")
    for path in ["/opt/ghidra/support/analyzeHeadless",
                 "/usr/lib/jvm/java-27-openjdk/bin/java",
                 "/usr/lib/jvm/java-27-openjdk/bin/javac"]:
        if not Path(path).is_file():
            raise SystemExit("Missing prerequisite: " + path)
    updated = update_section(original, "mcp_servers.rea", {
        "startup_timeout_sec": "60", "tool_timeout_sec": "600"})
    updated = update_section(updated, "mcp_servers.rea.env", {
        "GHIDRA_INSTALL_DIR": '"/opt/ghidra"',
        "JAVA_HOME": '"/usr/lib/jvm/java-27-openjdk"',
        "REA_ANALYSIS_PROVIDER": '"ghidra"'})
    after = tomllib.loads(updated)
    # Verify the update leaves every setting outside these selected keys intact.
    before_other = dict(data["mcp_servers"]["rea"])
    after_other = dict(after["mcp_servers"]["rea"])
    for current in [before_other, after_other]:
        for key in ["startup_timeout_sec", "tool_timeout_sec"]:
            current.pop(key, None)
        env = dict(current.get("env", {}))
        for key in ["GHIDRA_INSTALL_DIR", "JAVA_HOME", "REA_ANALYSIS_PROVIDER"]:
            env.pop(key, None)
        current["env"] = env
    assert before_other == after_other, "unrelated REA settings changed"
    data["mcp_servers"]["rea"] = after["mcp_servers"]["rea"]
    assert data == after, "unrelated Codex settings changed"
    if updated == original:
        print("REA Ghidra configuration is already current.")
        return
    print("".join(difflib.unified_diff(original.splitlines(True), updated.splitlines(True),
                                      fromfile=str(config), tofile=str(config))), end="")
    if args.dry_run:
        return
    if config.read_text() != original:
        raise SystemExit("Configuration changed during preparation; rerun to preserve current edits")
    backup = config.with_name(config.name + ".before-ghidra.bak")
    if not backup.exists():
        shutil.copy2(config, backup)
    config.write_text(updated)
    print(f"Updated {config}; backup: {backup}. Restart Codex to reconnect REA.")


if __name__ == "__main__":
    main()
