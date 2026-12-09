"""Importing projects from other DAWs into Cashout.

FL Studio `.flp` projects are read by Cashout's native engine, which contains
the reused LYNX-SHARE FLP reader (engine/third_party/lynx_flp). The engine
returns a neutral document; `flp_project` maps it into a Cashout project.

The source project is never modified: it is copied into a temporary folder
and thrown away afterwards. Samples it references are copied into the Cashout
library, and the import report says what could not be reproduced.
"""
from __future__ import annotations

import asyncio
import json
import shutil
import tempfile
from pathlib import Path

from fastapi import APIRouter, Depends, File, HTTPException, UploadFile

from .. import db, native_engine
from ..flp_project import build_project
from .routes_users import current_user_id

router = APIRouter(prefix="/api/import", tags=["import"])


@router.get("/flp/status")
def flp_status() -> dict:
    executable = native_engine.engine_executable()
    return {"available": executable is not None, "engine": str(executable) if executable else None}


@router.post("/flp")
async def import_flp(project: UploadFile = File(...), user_id: int = Depends(current_user_id)) -> dict:
    filename = project.filename or "project.flp"
    if Path(filename).suffix.lower() != ".flp":
        raise HTTPException(status_code=400, detail="only FL Studio .flp projects are supported here")

    work = Path(tempfile.mkdtemp(prefix="cashout-flp-"))
    source = work / "source.flp"
    neutral = work / "neutral.json"
    try:
        with source.open("wb") as handle:
            shutil.copyfileobj(project.file, handle)

        try:
            reply = await asyncio.to_thread(
                native_engine.engine.call,
                cmd="importFlp",
                path=str(source),
                out=str(neutral),
            )
        except native_engine.EngineUnavailable as exc:
            raise HTTPException(status_code=503, detail=f"the native engine is not available: {exc}") from exc

        if not reply.get("ok"):
            raise HTTPException(status_code=422, detail=reply.get("error") or "the FL Studio project could not be read")
        if not neutral.is_file():
            raise HTTPException(status_code=500, detail="the engine reported success but wrote no document")

        document = json.loads(neutral.read_text(encoding="utf-8"))
        data, report = build_project(document, user_id)
        title = Path(filename).stem or "Imported project"
        project_id = db.insert_project(name=title, data=data)
    finally:
        shutil.rmtree(work, ignore_errors=True)

    return {"id": project_id, "name": title, "report": report}
