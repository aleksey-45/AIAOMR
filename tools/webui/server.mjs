// AIAOMR WebUI — 极简 Node.js 演示服务（无第三方依赖）。
// 上传贝斯谱图片 -> 调用本机 aiaomr CLI -> 返回 .gp5。
import { createServer } from "node:http";
import { spawn } from "node:child_process";
import { randomUUID } from "node:crypto";
import { createReadStream } from "node:fs";
import { mkdir, writeFile, readdir, rm } from "node:fs/promises";
import path from "node:path";
import { fileURLToPath } from "node:url";

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "../..");
const EXE = process.env.AIAOMR_EXE ?? path.join(ROOT, "build", "ninja", "src", "cli", "aiaomr.exe");
const WORK = path.join(ROOT, "build", "tmp", "webui");
const PORT = Number(process.env.PORT ?? 8787);
const INDEX = path.join(path.dirname(fileURLToPath(import.meta.url)), "public", "index.html");

const jobs = new Map(); // id -> { status, gp5, song, log, summary }

function json(res, code, body) {
    res.writeHead(code, { "content-type": "application/json; charset=utf-8" });
    res.end(JSON.stringify(body));
}

function sanitize(text) {
    return String(text ?? "")
        .replace(/[^A-Za-z0-9_-]+/g, "_")
        .replace(/^_+|_+$/g, "")
        .slice(0, 40) || "aiaomr";
}

function readBody(req, limit = 120 * 1024 * 1024) {
    return new Promise((resolve, reject) => {
        const chunks = [];
        let size = 0;
        req.on("data", (chunk) => {
            size += chunk.length;
            if (size > limit) {
                reject(new Error("上传内容超过 120MB"));
                req.destroy();
                return;
            }
            chunks.push(chunk);
        });
        req.on("end", () => resolve(Buffer.concat(chunks).toString("utf8")));
        req.on("error", reject);
    });
}

function decodeDataUrl(dataUrl) {
    const match = /^data:image\/[a-z0-9.+-]+;base64,(.+)$/i.exec(dataUrl ?? "");
    if (!match) throw new Error("图片格式无效（只接受 data:image/base64）");
    return Buffer.from(match[1], "base64");
}

function runCli(args) {
    return new Promise((resolve) => {
        const child = spawn(EXE, args, { cwd: ROOT, windowsHide: true });
        const log = [];
        let stdout = "";
        let stderr = "";
        child.stdout.on("data", (data) => {
            stdout += data.toString();
            for (const line of stdout.split("\n")) {
                if (!line.trim().startsWith("{")) continue;
                try {
                    const event = JSON.parse(line);
                    if (event.event === "write.done") log.push("GP5 已写出");
                } catch {
                    // 非 JSON 行忽略
                }
            }
        });
        child.stderr.on("data", (data) => {
            stderr += data.toString();
            for (const line of data.toString().split("\n")) {
                if (line.trim()) log.push(line.trim());
            }
        });
        child.on("error", (error) => resolve({ code: -1, stdout, stderr: String(error), log }));
        child.on("close", (code) => resolve({ code, stdout, stderr, log }));
    });
}

async function convert(payload) {
    const files = Array.isArray(payload.files) ? payload.files : [];
    if (files.length === 0) throw new Error("请至少上传一张图片");
    if (files.length > 20) throw new Error("一次最多 20 张图片");
    const cls = payload.class === "V" ? "V" : "P";
    const id = randomUUID();
    const jobDir = path.join(WORK, id);
    const imageDir = path.join(jobDir, "images");
    const outDir = path.join(jobDir, "out");
    await mkdir(imageDir, { recursive: true });
    await mkdir(outDir, { recursive: true });

    const imagePaths = [];
    for (const [index, file] of files.entries()) {
        const imagePath = path.join(imageDir, `page_${String(index + 1).padStart(3, "0")}.png`);
        await writeFile(imagePath, decodeDataUrl(file.dataUrl));
        imagePaths.push(imagePath);
    }

    const song = sanitize(payload.song || "aiaomr");
    const args = ["run", "--input", ...imagePaths, "--out", outDir, "--song", song,
        "--class", cls, "--until", "write", "--provider", "stub", "--json"];
    if (cls === "V") args.push("--stitch-domain", "ordered_sequence");

    const result = await runCli(args);
    const entries = await readdir(outDir).catch(() => []);
    const gp5Name = entries.find((name) => name.toLowerCase().endsWith(".gp5"));
    if (!gp5Name) {
        const message = result.stderr.split("\n").filter(Boolean).slice(-3).join(" ") || "CLI 未产出 GP5";
        throw new Error(`生成失败：${message}`);
    }

    const summary = {};
    for (const line of result.stdout.split("\n")) {
        if (!line.trim().startsWith("{")) continue;
        try {
            const event = JSON.parse(line);
            if (event.event === "write.done") Object.assign(summary, event.data);
        } catch {
            // ignore
        }
    }
    jobs.set(id, {
        status: "done",
        gp5: path.join(outDir, gp5Name),
        song,
        log: result.log.slice(-8),
        summary,
    });
    return { id, song, summary, log: result.log.slice(-8), download: `/api/gp5/${id}` };
}

const server = createServer(async (req, res) => {
    try {
        const url = new URL(req.url, `http://${req.headers.host}`);
        if (req.method === "GET" && url.pathname === "/") {
            res.writeHead(200, { "content-type": "text/html; charset=utf-8" });
            createReadStream(INDEX).pipe(res);
            return;
        }
        if (req.method === "GET" && url.pathname.startsWith("/api/gp5/")) {
            const job = jobs.get(url.pathname.slice("/api/gp5/".length));
            if (!job?.gp5) return json(res, 404, { error: "文件不存在或已过期" });
            res.writeHead(200, {
                "content-type": "application/octet-stream",
                "content-disposition": `attachment; filename="${job.song}.gp5"`,
            });
            createReadStream(job.gp5).pipe(res);
            return;
        }
        if (req.method === "POST" && url.pathname === "/api/convert") {
            const payload = JSON.parse(await readBody(req));
            const result = await convert(payload);
            return json(res, 200, { ok: true, ...result });
        }
        json(res, 404, { error: "not found" });
    } catch (error) {
        json(res, 400, { ok: false, error: String(error.message ?? error) });
    }
});

server.listen(PORT, "127.0.0.1", () => {
    console.log(`AIAOMR WebUI: http://127.0.0.1:${PORT}`);
    console.log(`CLI: ${EXE}`);
});

process.on("SIGINT", async () => {
    await rm(WORK, { recursive: true, force: true }).catch(() => {});
    process.exit(0);
});
