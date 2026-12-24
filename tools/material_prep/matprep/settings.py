"""What the window remembers between runs (a small JSON file)."""
import json
import os


def path():
    p = os.environ.get("MATPREP_SETTINGS")  # tests and screenshots use their own file
    if p:
        return p
    base = os.environ.get("APPDATA") or os.path.join(os.path.expanduser("~"), ".config")
    return os.path.join(base, "ORIGENESIS_MaterialPrep", "settings.json")


def load():
    try:
        with open(path(), encoding="utf-8") as f:
            d = json.load(f)
        return d if isinstance(d, dict) else {}
    except (OSError, ValueError):
        return {}


def save(**values):
    d = load()
    d.update(values)
    try:
        os.makedirs(os.path.dirname(path()), exist_ok=True)
        with open(path(), "w", encoding="utf-8") as f:
            json.dump(d, f, ensure_ascii=False, indent=1)
    except OSError:
        pass  # not being able to remember is not worth an error window
