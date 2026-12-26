"""Run PRAIG/smt-fp-grandstaff on assessment/P/clarinet/viii_get_together (2 pages, 5100x6600).

Rebuilt minimal env under build/tmp/clarinet_omr/smt/env (Python 3.11.11, torch 2.6.0+cu124,
transformers 4.49.0); SMT repo commit 20d8240 code in ./smt_model + ./data_augmentation;
model in ./model (HF PRAIG/smt-fp-grandstaff, sha256 3B7266...C7E2).
Preprocessing identical to previous SMT runs: scale=min(2100/w, 2970/h), INTER_AREA,
Grayscale -> ToTensor [0,1], no invert, greedy decode maxlen 4353.
"""
import hashlib
import json
import sys
import time
from pathlib import Path

import cv2
import torch

ROOT = Path(r"E:\Workspace\AIAOMR")
HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from data_augmentation.data_augmentation import convert_img_to_tensor  # noqa: E402
from smt_model import SMTModelForCausalLM  # noqa: E402

MODEL = HERE / "model"
IMAGES = ROOT / "assessment/P/clarinet/viii_get_together/images"
OUT = HERE


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def main():
    device = "cuda" if torch.cuda.is_available() else "cpu"
    t0 = time.time()
    model = SMTModelForCausalLM.from_pretrained(str(MODEL)).to(device).eval()
    load_s = time.time() - t0
    rows = []
    for page in (1, 2):
        img_path = IMAGES / f"page_{page:03d}.png"
        raw = cv2.imread(str(img_path))
        h, w = raw.shape[:2]
        scale = min(2100 / w, 2970 / h)
        nw, nh = max(1, round(w * scale)), max(1, round(h * scale))
        img = cv2.resize(raw, (nw, nh), interpolation=cv2.INTER_AREA)
        tensor = convert_img_to_tensor(img).unsqueeze(0).to(device)
        t1 = time.time()
        with torch.no_grad():
            preds, _ = model.predict(tensor, convert_to_str=True)
        dt = time.time() - t1
        text = "".join(preds).replace("<b>", "\n").replace("<s>", " ").replace("<t>", "\t")
        (OUT / f"page_{page:03d}.txt").write_text(text, encoding="utf-8")
        row = {
            "page": page,
            "input": str(img_path),
            "input_sha256": sha256(img_path),
            "original": [w, h],
            "resized": [nw, nh],
            "tokens": len(preds),
            "chars": len(text),
            "infer_s": round(dt, 2),
        }
        rows.append(row)
        print(f"page {page} original={w}x{h} resized={nw}x{nh} tokens={len(preds)} chars={len(text)} infer={dt:.1f}s", flush=True)
    meta = {
        "model": str(MODEL),
        "model_repo": "PRAIG/smt-fp-grandstaff",
        "model_sha256": sha256(MODEL / "model.safetensors"),
        "code_repo": "antoniorv6/SMT",
        "code_commit": "20d8240c47b4a1851e9a5aa5a0ca3d0ddbc16da8",
        "device": device,
        "gpu": torch.cuda.get_device_name(0) if torch.cuda.is_available() else None,
        "torch": torch.__version__,
        "transformers": __import__("transformers").__version__,
        "python": sys.version.split()[0],
        "load_s": round(load_s, 2),
        "rows": rows,
        "total_infer_s": round(sum(r["infer_s"] for r in rows), 2),
        "preprocess": "scale=min(2100/w,2970/h); cv2.INTER_AREA; Grayscale->ToTensor [0,1]; no invert; greedy maxlen 4353",
        "truth": None,
        "note": "assessment/P/clarinet/viii_get_together is dev-only with no truth; no F1 computed. Clarinet (B-flat transposing, single staff) is OOD for a grandstaff pianoform model.",
    }
    (OUT / "run.json").write_text(json.dumps(meta, ensure_ascii=False, indent=2), encoding="utf-8")
    print("total infer_s", meta["total_infer_s"], "load_s", load_s, flush=True)


if __name__ == "__main__":
    main()
