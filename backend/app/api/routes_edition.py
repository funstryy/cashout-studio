"""Read-only description of the installed edition.

The frontend asks once at startup and uses it to decide which destinations
exist at all. Nothing here touches an AI system: it only reports which
capabilities the installation was packaged with.
"""
from __future__ import annotations

from fastapi import APIRouter

from ..edition import edition_info

router = APIRouter(prefix="/api/edition", tags=["edition"])


@router.get("")
def info() -> dict:
    return edition_info()
