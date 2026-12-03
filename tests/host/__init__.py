"""Host tests; support discovery and individual dotted unittest imports."""
from pathlib import Path
import sys

# Legacy helper families use sibling imports, as discovery/direct scripts do.
# Make the same helpers available to `python -m unittest tests.host.<module>`.
_helpers = str(Path(__file__).resolve().parent)
if _helpers not in sys.path:
    sys.path.insert(0, _helpers)
