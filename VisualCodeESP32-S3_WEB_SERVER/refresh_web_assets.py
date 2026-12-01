Import("env")
from pathlib import Path
import os

root = Path(env.subst("$PROJECT_DIR"))
help_file=root/'src'/'certificate_help.html'
if help_file.exists():
    help_text=help_file.read_text(encoding='utf-8')
    start='<!-- certificate-help:start -->';end='<!-- certificate-help:end -->'
    for name in ('local_settings.html','settings.html'):
        file=root/'src'/name
        text=file.read_text(encoding='utf-8')
        if start in text and end in text:
            a=text.index(start)+len(start);b=text.index(end,a)
            updated=text[:a]+help_text+text[b:]
            if updated!=text:file.write_text(updated,encoding='utf-8')
cmake = root / "src" / "CMakeLists.txt"
assets = [root / "src" / n for n in ("index.html", "settings.html", "sd.html", "dashboard.js", "access.html", "local_settings.html")]
if any(a.exists() and a.stat().st_mtime > cmake.stat().st_mtime for a in assets):
    os.utime(cmake, None)
