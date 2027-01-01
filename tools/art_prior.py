"""Authored texture sheets for the Drowned Prior.

Each sheet is greyscale and is multiplied by the model's vertex colours, so
white leaves a face as its vertex colour and darker texels shade it. A mesh
uses a sheet by naming it as its texture (Mesh('prior_art')) and giving explicit
UVs in texels. Sheets are stored with 16 grey levels and must be 16, 32 or 64
texels on each side.
"""


def blank(x, y):
    return 255


SHEETS = {
    'prior_art': (32, 32, blank),
}
