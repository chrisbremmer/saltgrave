"""Authored texture sheets for the husk, the spitter and the brute.

Each sheet is greyscale and is multiplied by the model's vertex colours, so
white leaves a face as its vertex colour and darker texels shade it. A mesh
uses a sheet by naming it as its texture (Mesh('husk_art')) and giving explicit
UVs in texels. Sheets are stored with 16 grey levels and must be 16, 32 or 64
texels on each side.
"""


def blank(x, y):
    return 255


SHEETS = {
    'husk_art': (32, 32, blank),
    'spit_art': (32, 32, blank),
    'brute_art': (32, 32, blank),
}
