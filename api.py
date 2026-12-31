import os
import subprocess
import tempfile
import threading
from pathlib import Path

from flask import Flask, jsonify, request

app = Flask(__name__)
app.config["MAX_CONTENT_LENGTH"] = 8 * 1024 * 1024

ENGINE = os.getenv("ENGINE_PATH", "/usr/local/bin/rbxenv")
TIMEOUT = int(os.getenv("JOB_TIMEOUT", "600"))
API_KEY = os.getenv("API_KEY", "")
job_lock = threading.Lock()


def response_error(message, status):
    return jsonify({"success": False, "output": None, "error": message}), status


def check_key():
    if API_KEY and request.headers.get("X-API-Key", "") != API_KEY:
        return response_error("Invalid or missing API key.", 401)
    return None


def run_logger(source):
    if not Path(ENGINE).is_file() or not os.access(ENGINE, os.X_OK):
        return {"success": False, "output": None, "error": "EnvLogger executable is missing."}, 500

    if not job_lock.acquire(blocking=False):
        return {"success": False, "output": None, "error": "Another job is already running."}, 429

    try:
        with tempfile.TemporaryDirectory(prefix="envlogger-") as workdir:
            root = Path(workdir)
            input_path = root / "input.luau"
            log_path = root / "output.log"
            input_path.write_bytes(source)

            try:
                result = subprocess.run(
                    [ENGINE, "--no-stdout", "--log", str(log_path), str(input_path)],
                    cwd=workdir,
                    capture_output=True,
                    text=True,
                    errors="replace",
                    timeout=TIMEOUT,
                    check=False,
                    env={"PATH": os.environ.get("PATH", "/usr/local/bin:/usr/bin:/bin"), "HOME": workdir},
                )
            except subprocess.TimeoutExpired:
                return {"success": False, "output": None, "error": f"Execution timed out after {TIMEOUT} seconds."}, 504

            output = log_path.read_text(encoding="utf-8", errors="replace") if log_path.exists() else ""
            if result.returncode != 0:
                error = result.stderr.strip() or result.stdout.strip() or f"EnvLogger exited with code {result.returncode}."
                return {"success": False, "output": output or None, "error": error}, 422

            return {"success": True, "output": output}, 200
    finally:
        job_lock.release()


@app.get("/")
def health():
    return jsonify({"success": True, "service": "LeakD EnvLogger API", "status": "online"})


@app.post("/upload")
def upload():
    denied = check_key()
    if denied:
        return denied

    uploaded = request.files.get("file")
    if uploaded is None or not uploaded.filename:
        return response_error('Missing multipart file field "file".', 400)

    source = uploaded.read()
    if not source:
        return response_error("Uploaded file is empty.", 400)

    result, status = run_logger(source)
    return jsonify(result), status


@app.post("/deobfuscate")
def deobfuscate():
    denied = check_key()
    if denied:
        return denied

    data = request.get_json(silent=True)
    if not isinstance(data, dict) or not isinstance(data.get("text"), str):
        return response_error('Expected JSON with a string field named "text".', 400)

    source = data["text"].encode("utf-8")
    if not source:
        return response_error("Text is empty.", 400)

    result, status = run_logger(source)
    return jsonify(result), status


@app.errorhandler(413)
def too_large(_error):
    return response_error("Input exceeds the 8 MB limit.", 413)


if __name__ == "__main__":
    app.run(host="0.0.0.0", port=int(os.getenv("PORT", "8080")))
