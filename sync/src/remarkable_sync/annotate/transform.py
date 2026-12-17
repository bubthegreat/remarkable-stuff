"""reMarkable .rm-coordinate -> PDF-point transform.

Calibrated against a real device export (What Leaders Really Do): reMarkable
places PDF annotations at a uniform scale of 72/226 points per .rm unit, with x
measured from the page centre (`.rm` x is centred at 0) and y from the page top.
Verified: rendered strokes land exactly where the device's own export puts them.
"""
from __future__ import annotations

from dataclasses import dataclass

RM_SCALE = 72.0 / 226.0  # PDF points per reMarkable unit (matches the device export)


@dataclass
class PageGeometry:
    pdf_w: float
    pdf_h: float


def rm_to_pdf(x: float, y: float, geom: PageGeometry) -> tuple[float, float]:
    """Map an .rm stroke point to PDF points on a page of the given size."""
    return x * RM_SCALE + geom.pdf_w / 2.0, y * RM_SCALE
