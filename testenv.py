"""Locations the host tests share.

The tests compile files owned by the nls-audio repository (control.c,
listen.c, capture.cpp and their headers). NLS_AUDIO_SRC names that source tree;
by default it is the nls-audio directory next to this repository.
"""
from pathlib import Path
import os

ROOT = Path(__file__).resolve().parent
AUDIO = Path(os.environ.get('NLS_AUDIO_SRC') or ROOT.parent / 'nls-audio')
INCLUDE = ROOT / 'include'
