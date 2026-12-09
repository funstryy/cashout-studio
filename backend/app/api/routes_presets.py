"""User presets for native instruments and effects."""
from __future__ import annotations

from typing import Any, Optional

from fastapi import APIRouter, Body, Depends, HTTPException, Query

from .. import presets
from .routes_users import current_user_id

router = APIRouter(prefix="/api/presets", tags=["presets"])


@router.get("")
def list_presets(kind: Optional[str] = Query(default=None),
                 user_id: int = Depends(current_user_id)) -> list[dict]:
    return presets.list_presets(user_id, kind)


@router.post("")
def save_preset(payload: dict = Body(...),
                user_id: int = Depends(current_user_id)) -> dict:
    try:
        return presets.save_preset(
            user_id,
            str(payload.get("name") or "Preset"),
            str(payload.get("kind") or "instrument"),
            payload.get("state") or {},
        )
    except ValueError as exc:
        raise HTTPException(status_code=400, detail=str(exc)) from None


@router.patch("/{preset_id}")
def rename_preset(preset_id: str, payload: dict = Body(...),
                  user_id: int = Depends(current_user_id)) -> dict:
    renamed = presets.rename_preset(user_id, preset_id, str(payload.get("name") or ""))
    if renamed is None:
        raise HTTPException(status_code=404, detail="preset not found")
    return renamed


@router.delete("/{preset_id}")
def delete_preset(preset_id: str, user_id: int = Depends(current_user_id)) -> dict:
    if not presets.delete_preset(user_id, preset_id):
        raise HTTPException(status_code=404, detail="preset not found")
    return {"ok": True}
