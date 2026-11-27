#!/bin/sh
# Find the Python that has hypnomix, then run the bridge. Override with either of:
#   HYPNOMIX_PYTHON=/path/to/python          (and HYPNOMIX_SRC=/path/to/hypnomix-checkout if not installed)
#   ~/.config/hypnomix/daw.conf  with lines  python=/path/to/python  and  src=/path/to/checkout
here=$(cd "$(dirname "$0")" && pwd)
conf="$HOME/.config/hypnomix/daw.conf"
if [ -f "$conf" ]; then
  [ -z "$HYPNOMIX_PYTHON" ] && HYPNOMIX_PYTHON=$(sed -n 's/^python=//p' "$conf" | head -1)
  [ -z "$HYPNOMIX_SRC" ] && HYPNOMIX_SRC=$(sed -n 's/^src=//p' "$conf" | head -1)
fi
# a checkout named by src= has to be importable while the candidates are probed
[ -n "$HYPNOMIX_SRC" ] && export PYTHONPATH="$HYPNOMIX_SRC${PYTHONPATH:+:$PYTHONPATH}"
if [ -z "$HYPNOMIX_PYTHON" ]; then
  for p in "$HOME/hypnomix/.venv/bin/python" \
           "/Applications/Hypnomix.app/Contents/Resources/python/bin/python3" \
           "$(command -v python3)"; do
    if [ -x "$p" ] && "$p" -c "import hypnomix" 2>/dev/null; then HYPNOMIX_PYTHON=$p; break; fi
  done
fi
if [ -z "$HYPNOMIX_PYTHON" ]; then
  echo "hypnomix not found: install it, or set python= in $conf" >&2
  exit 127
fi
export PYTHONUNBUFFERED=1
exec "$HYPNOMIX_PYTHON" "$here/hypnomix_bridge.py" "$@"
