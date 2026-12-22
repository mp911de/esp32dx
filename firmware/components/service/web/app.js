"use strict";

const KEY_CODES = {
	Escape: 1, Digit1: 2, Digit2: 3, Digit3: 4, Digit4: 5, Digit5: 6, Digit6: 7, Digit7: 8, Digit8: 9, Digit9: 10,
	Digit0: 11, Minus: 12, Equal: 13, Backspace: 14, Tab: 15, KeyQ: 16, KeyW: 17, KeyE: 18, KeyR: 19, KeyT: 20,
	KeyY: 21, KeyU: 22, KeyI: 23, KeyO: 24, KeyP: 25, BracketLeft: 26, BracketRight: 27, Enter: 28, ControlLeft: 29,
	KeyA: 30, KeyS: 31, KeyD: 32, KeyF: 33, KeyG: 34, KeyH: 35, KeyJ: 36, KeyK: 37, KeyL: 38, Semicolon: 39,
	Quote: 40, Backquote: 41, ShiftLeft: 42, Backslash: 43, KeyZ: 44, KeyX: 45, KeyC: 46, KeyV: 47, KeyB: 48,
	KeyN: 49, KeyM: 50, Comma: 51, Period: 52, Slash: 53, ShiftRight: 54, NumpadMultiply: 55, AltLeft: 56,
	Space: 57, CapsLock: 58, F1: 59, F2: 60, F3: 61, F4: 62, F5: 63, F6: 64, F7: 65, F8: 66, F9: 67, F10: 68,
	NumLock: 69, ScrollLock: 70, Numpad7: 71, Numpad8: 72, Numpad9: 73, NumpadSubtract: 74, Numpad4: 75,
	Numpad5: 76, Numpad6: 77, NumpadAdd: 78, Numpad1: 79, Numpad2: 80, Numpad3: 81, Numpad0: 82,
	NumpadDecimal: 83, IntlBackslash: 86, F11: 87, F12: 88, NumpadEnter: 96, ControlRight: 97, NumpadDivide: 98,
	PrintScreen: 99, AltRight: 100, Home: 102, ArrowUp: 103, PageUp: 104, ArrowLeft: 105, ArrowRight: 106,
	End: 107, ArrowDown: 108, PageDown: 109, Insert: 110, Delete: 111, Pause: 119, MetaLeft: 125, MetaRight: 126,
	ContextMenu: 127,
};
const KEYBOARD = [
	"Escape:Esc:1.3 :0.7 F1 F2 F3 F4 :0.5 F5 F6 F7 F8 :0.5 F9 F10 F11 F12 | PrintScreen:Druck ScrollLock:Rollen Pause",
	"Backquote:^ Digit1 Digit2 Digit3 Digit4 Digit5 Digit6 Digit7 Digit8 Digit9 Digit0 Minus:ß Equal:´ Backspace:⌫:2 | Insert:Einfg Home:Pos1 PageUp:Bild↑",
	"Tab:Tab:1.5 KeyQ KeyW KeyE KeyR KeyT KeyY:Z KeyU KeyI KeyO KeyP BracketLeft:Ü BracketRight:+ Enter:Enter:1.5 | Delete:Entf End:Ende PageDown:Bild↓",
	"CapsLock:Caps:1.8 KeyA KeyS KeyD KeyF KeyG KeyH KeyJ KeyK KeyL Semicolon:Ö Quote:Ä Backslash:# :1.2 | : : :",
	"ShiftLeft:Shift:1.3 IntlBackslash:< KeyZ:Y KeyX KeyC KeyV KeyB KeyN KeyM Comma:, Period:. Slash:- ShiftRight:Shift:2.7 | : ArrowUp:↑ :",
	"ControlLeft:Strg:1.5 AltLeft:Alt:1.5 Space::7 AltRight:AltGr:1.5 ControlRight:Strg:1.5 :2 | ArrowLeft:← ArrowDown:↓ ArrowRight:→",
];
const LATCHING = /^(Shift|Control|Alt)/;
const SYMBOLS = {
	wifi: ["0 0 24 19", '<path fill="none" stroke-width="3" d="M2.5 7.1A13 13 0 0 1 21.5 7.1"/>', '<path fill="none" stroke-width="3" d="M6.2 10.6A8 8 0 0 1 17.8 10.6"/>', '<path d="M12 17.2l-3.1-3.2a4.4 4.4 0 0 1 6.2 0z"/>'],
	on: ["0 0 22 18", '<path d="M1.5 6.5h4l5.5-4.5v14l-5.5-4.5h-4z"/>', '<path fill="none" stroke-width="2" d="M14.8 5.8A5 5 0 0 1 14.8 12.2"/>', '<path fill="none" stroke-width="2" d="M17.9 3.2A9 9 0 0 1 17.9 14.8"/>'],
	off: ["0 0 22 18", '<path d="M1.5 6.5h4l5.5-4.5v14l-5.5-4.5h-4z"/>', '<path fill="none" stroke-width="2" d="M15 6l6 6M21 6l-6 6"/>'],
	folder: ["0 0 16 12", '<path d="M0 1h6v2h10v9H0zM1 4v7h14V4z"/>'],
	hd: ["0 0 16 12", '<path d="M0 1h16v10H0zM1 2v8h14V2zM2 3h7v1H2zM2 5h7v1H2zM2 7h7v1H2z"/>', '<path class="lamp" d="M10 5h4v2h-4z"/>'],
	fd: ["0 0 16 12", '<path d="M0 1h16v10H0zM1 2v8h14V2zM2 5h8v2H2z"/>', '<path class="lamp" d="M11 4h3v4h-3z"/>'],
	cd: ["0 0 16 12", '<path d="M0 1h16v10H0zM1 2v8h14V2zM2 4h12v1H2z"/>', '<path class="lamp" d="M10 7h4v2h-4z"/>'],
	file: ["0 0 16 12", '<path d="M3 0h7v1h1v1h1v1h1v9H3zM4 1v10h8V4H9V1z"/>'],
	text: ["0 0 16 12", '<path d="M3 0h7v1h1v1h1v1h1v9H3zM4 1v10h8V4H9V1zM5 5h6v1H5zM5 7h6v1H5zM5 9h4v1H5z"/>'],
	zip: ["0 0 16 12", '<path d="M3 0h7v1h1v1h1v1h1v9H3zM4 1v10h8V4H9V1zM7 1h1v1H7zM6 2h1v1H6zM7 3h1v1H7zM6 4h1v1H6zM6 5h2v3H6z"/>'],
	exe: ["0 0 16 12", '<path d="M0 1h16v10H0zM1 4v6h14V4zM3 5h1v1H3zM4 6h1v1H4zM3 7h1v1H3zM6 8h4v1H6z"/>'],
};
const SCROLLBACK = 200000;
const HISTORY = 120;
const RETRY_MS = 1500;
const BUSY_MS = 10000;
const PART_BYTES = 262144;
const CRC = Uint32Array.from({ length: 256 }, (_, sum) => {
	for (let bit = 0; bit < 8; bit++) {
		sum = sum & 1 ? 0xEDB88320 ^ (sum >>> 1) : sum >>> 1;
	}
	return sum;
});
const SOUND_RATE = 44100;
const SOUND_SETTLE_S = 0.2;
const SOUND_LEAD_S = 0.045;
const SOUND_LAG_MAX_S = 0.4;
const FLOPPY_BYTES = 2949120;
const MODES = { diagnostics: "Diagnostics", recovery: "Recovery" };
const KINDS = { keyboard: "Keyboard", mouse: "Mouse", other: "Other device" };
const BUSY = ["starting", "scanning", "pairing"];
const FAILED = ["lost", "silent", "refused", "wrong_code", "timeout", "gone"];

const $ = (id) => document.getElementById(id);
function el(tag, props, ...kids) {
	const node = Object.assign(document.createElement(tag), typeof props === "string" ? { className: props } : props);
	node.append(...kids.flat(3).filter((kid) => kid || kid === 0));
	return node;
}
function icon(name, label, dim = []) {
	const [box, ...parts] = SYMBOLS[name];
	const holder = el("span", "sym");
	holder.innerHTML = `<svg viewBox="${box}" ${label ? `role="img" aria-label="${label}"` : 'aria-hidden="true"'}>${parts.map((part, i) => (dim.includes(i) ? `<g class="off">${part}</g>` : part)).join("")}</svg>`;
	return holder;
}
const strength = (signal) => (signal >= -60 ? "Strong" : signal >= -72 ? "Good" : "Weak");
const signal = (level) => icon("wifi", strength(level), [[0, 1], [0], []][level >= -60 ? 2 : level >= -72 ? 1 : 0]);
const bar = (percent, warn) => el("i", { className: `bar${warn ? " amb" : ""}`, style: `--v:${percent}%` });
const pad = (value) => String(value).padStart(2, "0");
const clock = (date) => `${pad(date.getHours())}:${pad(date.getMinutes())}`;
const when = (modified) => {
	const date = new Date(typeof modified === "number" ? modified * 1000 : modified);
	return modified && !Number.isNaN(date.getTime()) ? `${date.getFullYear()}-${pad(date.getMonth() + 1)}-${pad(date.getDate())} ${clock(date)}` : "";
};
const bytes = (size) => {
	const unit = size < 1024 ? 0 : size < 1048576 ? 1 : size < 1073741824 ? 2 : 3;
	const value = size / 1024 ** unit;
	return `${unit > 1 && value < 100 ? +value.toPrecision(3) : Math.round(value)} ${["B", "KB", "MB", "GB"][unit]}`;
};
const base = (path) => path.slice(path.lastIndexOf("/") + 1);
const compare = (a, b) => (a < b ? -1 : a > b ? 1 : 0);
const byName = (a, b) => compare(b.type === "folder", a.type === "folder")
	|| compare(a.name.toLowerCase(), b.name.toLowerCase()) || compare(a.name, b.name);

const store = { images: { active: "", images: [] }, discs: [], networks: [] };
const past = {};
const ui = {
	tab: "desktop", topic: "", captured: false, keyboard: false, sound: false, follow: true,
	path: "/", inside: "", selected: "", writable: true, ssid: "", searched: false, job: null, bays: "", sort: {},
};
const decoder = new TextDecoder();
let socket;

function connect() {
	socket = new WebSocket(`${location.protocol === "https:" ? "wss" : "ws"}://${location.host}/api/v1/socket`);
	socket.binaryType = "arraybuffer";
	socket.onopen = () => receive("link", true);
	socket.onmessage = ({ data }) => {
		if (typeof data === "string") {
			const message = JSON.parse(data);
			receive(message.t, message.d);
		} else {
			receive("log", decoder.decode(data, { stream: true }));
		}
	};
	socket.onclose = () => {
		receive("link", false);
		setTimeout(connect, RETRY_MS);
	};
}
const send = (...words) => socket.readyState === WebSocket.OPEN && socket.send(words.join(" "));

async function transfer(method, url, options) {
	for (let limit = 0; ;) {
		const reply = await fetch(url, { method, ...options });
		if (reply.ok) {
			return reply;
		}
		if (reply.status !== 429) {
			throw new Error((await reply.text()) || `The Device answered ${reply.status}.`);
		}
		const left = (limit ||= Date.now() + BUSY_MS) - Date.now();
		if (left <= 0) {
			throw new Error("The Device is busy with other transfers. Nothing was changed.");
		}
		say("The Device is busy. Waiting up to 10 seconds.");
		await new Promise((resolve) => setTimeout(resolve, Math.min(left, 1000 * (Number(reply.headers.get("Retry-After")) || 1))));
	}
}
const call = async (method, url, body) => (await transfer(method, url, { body })).json();

async function download(name, size) {
	const href = `${route("/content")}?${query("path", join(name))}`;
	try {
		size && await (await transfer("GET", href, { headers: { Range: "bytes=0-0" } })).arrayBuffer();
		el("a", { href, download: name }).click();
	} catch (error) {
		say(error.message, true);
	}
}

function receive(topic, data) {
	store[topic] = data;
	(views[topic] || panel)(data, topic);
}

function local(change) {
	Object.assign(ui, change);
	if (!$(`panel-${ui.tab}`)) {
		ui.tab = "desktop";
	}
	for (const tab of $("tabs").children) {
		const name = tab.id.slice(4);
		$(`panel-${name}`).hidden = name !== ui.tab;
		tab.ariaSelected = String(name === ui.tab);
		tab.tabIndex = name === ui.tab ? 0 : -1;
	}
	const topic = ui.tab === "desktop" || ui.tab === "files" ? "" : ui.tab;
	if (topic !== ui.topic) {
		ui.topic && send("unsub", ui.topic);
		topic && send("sub", topic);
		ui.topic = topic;
	}
	$("monitor").classList.toggle("cap", ui.captured);
	$("capture-button").textContent = ui.captured ? "Release" : "Capture";
	$("capture-hint").textContent = ui.captured ? "Ctrl+Alt+G releases" : "";
	$("keyboard").hidden = !ui.keyboard;
	$("keyboard-button").ariaExpanded = String(ui.keyboard);
	$("sound").replaceChildren(icon(ui.sound ? "on" : "off", ui.sound ? "Sound on" : "Sound off"));
	$("sound").ariaPressed = String(ui.sound);
	$("follow").ariaPressed = String(ui.follow);
	files();
}

function tabs() {
	const list = [["desktop", "Remote desktop"], ["files", "File explorer"], ...(store.panels || [])];
	for (const [name] of store.panels || []) {
		$(`panel-${name}`) || $("main").append(el("section", { id: `panel-${name}`, className: "pane", role: "tabpanel", hidden: true }));
	}
	$("tabs").replaceChildren(...list.map(([name, label]) =>
		el("button", { type: "button", id: `tab-${name}`, className: "flat", role: "tab", onclick: () => local({ tab: name }) }, label)));
	local({});
}

function table({ title, cols, rows }, topic) {
	const types = cols.map((col) => col.split(":")[1] || "");
	const numeric = (i) => /^[n%]/.test(types[i]);
	const key = `${topic}/${title}`;
	const [at, dir] = ui.sort[key] || [];
	const order = (a, b) => dir * (numeric(at) ? a[at] - b[at] : compare(String(a[at]).toLowerCase(), String(b[at]).toLowerCase()));
	const cell = (value, type) => (type[0] === "%" ? el("td", 0, bar(value, type[1]), `${value} %`) : el("td", type, value));
	return el("div", "scroll", el("table", 0,
		el("thead", 0, el("tr", 0, cols.map((col, i) => el("th", { className: types[i] === "n" ? "n" : "", ariaSort: i === at ? (dir > 0 ? "ascending" : "descending") : null },
			el("button", { type: "button", className: "flat", onclick: () => {
				ui.sort[key] = [i, i === at ? -dir : numeric(i) ? -1 : 1];
				panel(store[topic], topic, true);
			} }, col.split(":")[0], el("i")))))),
		el("tbody", 0, (at === undefined ? rows : [...rows].sort(order)).map((row) => el("tr", 0, row.map((value, i) => cell(value, types[i])))))));
}
const facts = (rows) => rows.map(([label, value]) => [el("dt", 0, label), el("dd", 0, value)]);

function panel(data, topic, again) {
	const holder = $(`panel-${topic}`);
	if (!holder) {
		return;
	}
	for (const meter of again ? [] : data.meters) {
		for (const [label, value] of meter.series) {
			const key = `${topic}/${meter.title}/${label}`;
			past[key] = [...(past[key] || []), value].slice(-HISTORY);
		}
	}
	const selection = getSelection();
	if (!selection.isCollapsed && holder.contains(selection.anchorNode)) {
		return;
	}
	const heads = () => [...holder.querySelectorAll("th button")];
	const focused = heads().indexOf(document.activeElement);
	holder.replaceChildren(...[
		el("div", "meters", data.meters.map((meter) => {
			const graph = el("div", "graph");
			graph.innerHTML = `<svg viewBox="0 0 ${HISTORY - 1} 100" preserveAspectRatio="none">${meter.series.map(([label], i) => {
				const points = past[`${topic}/${meter.title}/${label}`];
				return `<polyline class="k${i + 1}" points="${points.map((value, x) => `${HISTORY - points.length + x},${100 - value}`).join(" ")}"/>`;
			}).join("")}</svg>`;
			return [
				el("div", "card", el("h3", "lg", meter.title), el("div", { className: "gauge", style: `--v:${meter.value}%` }, meter.text)),
				el("div", "card", el("h3", "lg legend", meter.series.map(([label], i) => el("span", 0, el("i", `led k${i + 1}`), label))), graph),
			];
		})),
		el("div", "facts", data.facts.map((fact) => el("div", "card", el("h3", "lg", fact.title), el("dl", 0, facts(fact.rows))))),
		data.tables.map((entry) => [el("h2", "lg sub", entry.title), table(entry, topic)]),
	].flat(2));
	heads()[focused]?.focus();
}

function ask(title, action, fields = []) {
	$("ask-title").textContent = title;
	$("ask-ok").textContent = action;
	const inputs = fields.filter((field) => field.name)
		.map((field) => [field.name, el("input", { id: `ask-${field.name}`, value: field.value ?? "", required: true, ...field.props })]);
	$("ask-fields").replaceChildren(...fields.map((field) => (field.name
		? el("label", 0, field.label, inputs.find(([name]) => name === field.name)[1]) : el("p", 0, field.text))));
	return new Promise((resolve) => {
		$("ask").onclose = () => resolve($("ask").returnValue === "ok"
			? Object.fromEntries(inputs.map(([name, input]) => [name, input.value.trim()])) : null);
		$("ask").returnValue = "cancel";
		$("ask").showModal();
	});
}

const join = (name) => `${ui.path === "/" ? "" : ui.path}/${name}`;
const route = (suffix = "") => `/api/v1/${ui.inside ? "image" : "files"}${suffix}`;
const query = (key, path) => `${ui.inside ? `image=${encodeURIComponent(ui.inside)}&` : ""}${key}=${encodeURIComponent(path)}`;
const wall = (milliseconds) => Math.floor(milliseconds / 1000) - new Date(milliseconds).getTimezoneOffset() * 60;
const kept = (verb, name, reply) => (reply.name && reply.name !== name ? `${verb} ${name} as ${reply.name}.` : `${verb} ${name}.`);
const disc = () => store.status?.system.cdrom || "";
const writable = () => ui.inside ? ui.listed : !(disc() && (ui.path === disc() || ui.path.startsWith(`${disc()}/`)));
const chosen = () => store.files?.entries.find((entry) => entry.name === ui.selected);
const ends = (entry, suffix) => entry.type === "file" && entry.name.toLowerCase().endsWith(suffix);
const SUFFIXES = [["cd", /\.iso$/i], ["zip", /\.zip$/i], ["text", /\.(txt|bat|ini|cfg)$/i], ["exe", /\.(exe|com)$/i]];
const kind = (entry) => (entry.type === "folder" ? (ui.path === "/discs" && !ui.inside ? "cd" : "folder")
	: ends(entry, ".img") ? (entry.size > FLOPPY_BYTES ? "hd" : "fd") : SUFFIXES.find(([, test]) => test.test(entry.name))?.[0] || "file");

function say(text, error = false) {
	$("files-message").textContent = text;
	$("files-message").classList.toggle("error", error);
	if (error && ui.tab !== "files") {
		views.log(`${text}\n`);
	}
}

async function open(path = ui.path, image = ui.inside) {
	const before = ui.inside;
	ui.inside = image;
	try {
		const listing = await call("GET", `${route()}?${query("path", path)}`);
		store.images = await call("GET", "/api/v1/images").catch(() => store.images);
		store.discs = await call("GET", "/api/v1/files?path=%2Fdiscs").then((reply) => reply.entries, () => []);
		ui.path = image ? path : listing.path;
		ui.listed = listing.writable;
		store.card = listing.total ? listing : store.card;
		store.files = { entries: listing.entries.sort(byName) };
		ui.selected = "";
		ui.bays = "";
		views.status(store.status);
		files();
	} catch (error) {
		ui.inside = before;
		say(error.message, true);
	}
}

async function run(done, work) {
	try {
		const reply = await work();
		say(typeof done === "function" ? done(reply) : done);
	} catch (error) {
		say(error.message, true);
	}
	await open();
}

const insert = (drive, path, done) => run(done, () =>
	call("POST", `/api/v1/guest/media?drive=${drive}${path ? `&path=${encodeURIComponent(path)}` : ""}`));
const activate = (name) => run(`${name} starts with the next Guest restart.`, () =>
	call("POST", `/api/v1/images/active?name=${encodeURIComponent(name)}`));

const checksum = (data) => (~data.reduce((sum, byte) => CRC[(sum ^ byte) & 255] ^ (sum >>> 8), -1) >>> 0).toString(16);

async function put(file) {
	const url = `${route("/content")}?${query("path", join(file.name))}&wall_time=${wall(file.lastModified)}`;
	if (file.size <= PART_BYTES) {
		return call("PUT", url, file);
	}
	const id = [...crypto.getRandomValues(new Uint8Array(8))].map((byte) => byte.toString(16).padStart(2, "0")).join("");
	for (let offset = 0; ;) {
		const part = await file.slice(offset, offset + PART_BYTES).arrayBuffer();
		const reply = await call("PUT", `${url}&id=${id}&offset=${offset}&total=${file.size}&crc=${checksum(new Uint8Array(part))}`, part);
		if (reply.complete) {
			return reply;
		}
		offset = reply.offset;
		say(`Uploading ${file.name}, ${Math.floor(100 * offset / file.size)} %`);
	}
}

async function upload(list) {
	for (const file of list) {
		say(`Uploading ${file.name}`);
		await run((reply) => kept("Uploaded", file.name, reply), () => put(file));
	}
}

function archive(action, entry) {
	const verb = action === "zip" ? "Zipp" : "Unzipp";
	return job(`${verb}ing`, `${verb}ed`, entry.name, `/api/v1/files/${action}?path=${encodeURIComponent(join(entry.name))}`);
}

async function job(doing, done, name, address) {
	say(`${doing} ${name}`);
	ui.job = `${done} ${name}.`;
	ui.finished = ui.serial;
	try {
		views.job(await call("POST", address));
	} catch (error) {
		ui.job = null;
		say(error.message, true);
	}
}

const TOOLS = [
	["upload", "Upload", () => writable(), () => $("upload-input").click()],
	["folder", "New folder", () => writable(), async () => {
		const reply = await ask("New folder", "Create", [{ name: "name", label: "Name" }]);
		reply && run((made) => kept("Created", reply.name, made), () =>
			call("POST", `${route("/folder")}?${query("path", join(reply.name))}&wall_time=${wall(Date.now())}`));
	}],
	["image", "New Disk image", () => !ui.inside, async () => {
		const reply = await ask("New Disk image", "Create", [
			{ name: "name", label: "File name", value: "disk.img", props: { pattern: "[A-Za-z0-9._-]+\\.img" } },
			{ name: "size", label: "Size in MB", value: "64", props: { type: "number", min: 1, max: 2047 } },
			{ text: "Blank. Partition and format it in the Guest." },
		]);
		if (reply) {
			await job("Creating", "Created", reply.name, `/api/v1/images?name=${encodeURIComponent(reply.name)}&size_mb=${reply.size}`);
			ui.path === "/images" || open("/images");
		}
	}],
	0,
	["download", "Download", (entry) => entry?.type === "file", (entry) => download(entry.name, entry.size)],
	["rename", "Rename", (entry) => entry && writable() && join(entry.name) !== disc(), async (entry) => {
		const reply = await ask(`Rename ${entry.name}`, "Rename", [{ name: "name", label: "New name", value: entry.name }]);
		reply && reply.name !== entry.name && run((moved) => `Renamed to ${moved.name || reply.name}.`, () =>
			call("POST", `${route("/move")}?${query("from", join(entry.name))}&to=${encodeURIComponent(join(reply.name))}`));
	}],
	["zip", "Zip", (entry) => entry && !ui.inside && (entry.type === "folder" || ends(entry, ".zip")), (entry) =>
		archive(entry.type === "folder" ? "zip" : "unzip", entry)],
	["open", "Open", (entry) => entry && (entry.type === "folder" || (!ui.inside && ends(entry, ".img"))), (entry) =>
		(entry.type === "folder" ? open(join(entry.name)) : open("/", join(entry.name)))],
	["delete", "Delete", (entry) => entry && writable() && join(entry.name) !== disc(), async (entry) => {
		(await ask(`Delete ${entry.name}?`, "Delete", [{ text: "This cannot be undone." }]))
			&& run(`Deleted ${entry.name}.`, () => call("DELETE", `${route()}?${query("path", join(entry.name))}`));
	}],
];
const OPEN = TOOLS.find((tool) => tool[0] === "open");

function fits(entry) {
	if (!entry || ui.inside) {
		return [];
	}
	return [
		ends(entry, ".img") && entry.size <= FLOPPY_BYTES && ["A:", () => insert("floppy", join(entry.name), `${entry.name} is in drive A:.`)],
		ends(entry, ".img") && ui.path === "/images" && ["C: next restart", () => activate(entry.name)],
		ui.path === "/discs" && (entry.type === "folder" || ends(entry, ".iso"))
			&& ["CD-ROM", () => insert("cdrom", join(entry.name), `Requested insertion of ${entry.name}.`)],
	].filter(Boolean);
}

function files() {
	if (!store.files) {
		return;
	}
	const entry = chosen();
	const offers = fits(entry);
	$("tools").replaceChildren(
		...TOOLS.map((tool) => (tool ? el("button", {
			type: "button", id: `${tool[0]}-button`, className: tool[0] === "delete" ? "no" : "",
			hidden: tool[0] === "image" && Boolean(ui.inside), disabled: !tool[2](entry), onclick: () => tool[3](entry),
		}, tool[0] === "zip" && entry && ends(entry, ".zip") ? "Unzip" : tool[1]) : el("span", "sep"))),
		el("select", { id: "insert-select", ariaLabel: "Insert into a drive", disabled: !offers.length, onchange: (event) => offers[event.target.value][1]() },
			el("option", { value: "", hidden: true }, "Insert…"), offers.map(([label], index) => el("option", { value: index }, label))));
	const crumb = (label, path, image) => el("button", { type: "button", className: "flat", onclick: () => open(path, image) }, `${label}\\`);
	const walk = (path, image, last) => path.split("/").filter(Boolean).map((part, index, parts) =>
		(last && index === parts.length - 1 ? crumb(part, "/", last) : crumb(part, `/${parts.slice(0, index + 1).join("/")}`, image)));
	$("crumbs").replaceChildren(crumb("SD:", "/", ""), ...walk(ui.inside || ui.path, "", ui.inside), ...(ui.inside ? walk(ui.path, ui.inside, "") : []));
	$("files-note").hidden = writable();
	const card = store.card;
	$("usage").replaceChildren(...(card ? [`${bytes(card.total - card.free)} used`, bar(100 * (card.total - card.free) / card.total), `${bytes(card.free)} free`] : []));
	const hold = (item) => {
		const full = join(item.name);
		const system = store.status?.system || {};
		return ui.inside ? "" : full === disc() ? "CD-ROM IN USE" : full === system.floppy?.source ? "A: IN USE"
			: ui.path !== "/images" ? "" : item.name === system.attached ? "C: IN USE" : item.name === store.images.active ? "C: NEXT RESTART" : "";
	};
	const glyph = (item) => {
		const holder = icon(kind(item), "");
		holder.classList.toggle("on", Boolean(hold(item)));
		return holder;
	};
	$("files").tBodies[0].replaceChildren(...store.files.entries.map((item) => el("tr", {
		ariaSelected: String(item.name === ui.selected),
		onclick: () => local({ selected: item.name }),
		ondblclick: () => OPEN[2](item) && OPEN[3](item),
	},
	el("td", 0, glyph(item), item.type === "folder" ? el("button", {
		type: "button", className: "flat dir", ariaLabel: `Open ${item.name}`,
		onclick: (event) => {
			event.stopPropagation();
			open(join(item.name));
		},
	}, item.name) : item.name),
	el("td", 0, hold(item) && el("span", "hold", hold(item))),
	el("td", "n", item.type === "folder" ? "<DIR>" : bytes(item.size)),
	el("td", "n", when(item.modified)))));
	for (const row of $("files").rows) {
		row.dataset.name = row.cells[0].textContent;
	}
}

function bays() {
	const status = store.status;
	const system = status.system;
	const floppy = system.floppy?.source || "";
	const optical = status.device?.optical;
	const images = store.images.images;
	const size = (list, name) => {
		const found = list.find((entry) => entry.name === name);
		return found?.size ? bytes(found.size) : "";
	};
	const floppies = ui.inside ? [] : (store.files?.entries || []).filter((entry) => ends(entry, ".img") && entry.size <= FLOPPY_BYTES);
	const list = [
		{ id: "floppy", kind: "fd", name: "A:", medium: base(floppy), size: floppy.slice(0, floppy.lastIndexOf("/")), eject: () => insert("floppy", "", "Drive A: is empty."),
			options: floppies.map((entry) => [entry.name, join(entry.name), () => insert("floppy", join(entry.name), `${entry.name} is in drive A:.`)]) },
		{ id: "disk", kind: "hd", name: "C:", medium: system.attached || "", size: size(images, system.attached),
			next: store.images.active !== (system.attached || "") ? store.images.active : "",
			options: images.sort(byName).map((entry) => [entry.name, entry.name, () => activate(entry.name)]) },
		{ id: "disc", kind: "cd", name: "Virtual CD-ROM", medium: base(disc()), size: disc().slice(0, disc().lastIndexOf("/")), eject: () => insert("cdrom", "", "Virtual CD-ROM eject requested."),
			options: store.discs.sort(byName).filter((entry) => entry.type === "folder" || ends(entry, ".iso"))
				.map((entry) => [entry.name, `/discs/${entry.name}`, () => insert("cdrom", `/discs/${entry.name}`, `Requested insertion of ${entry.name}.`)]) },
		...(optical ? [{ id: "optical", kind: "cd", name: "USB", medium: optical,
			eject: () => run(`Eject requested for ${optical}.`, () => call("POST", "/api/v1/optical/eject")) }] : []),
		{ id: "card", kind: "sd", name: "SD", medium: status.storage.message.replace(/^Storage: /, ""), size: store.card ? bytes(store.card.total) : "" },
	];
	for (const lamp of document.querySelectorAll(".bay.hd")) {
		lamp.classList.toggle("lit", system.led);
	}
	const key = JSON.stringify(list, (name, value) => (typeof value === "function" ? 1 : value));
	if (key === ui.bays) {
		return;
	}
	ui.bays = key;
	for (const holder of [$("quick"), $("media")]) {
		const prefix = holder.id === "quick" ? "quick-" : "";
		holder.replaceChildren(...list.filter((bay) => bay.id === "card" || bay.id === "optical" || "cdrom" in system).map((bay) =>
			el("li", `bay ${bay.kind}${bay.medium ? "" : " empty"}${bay.kind === "hd" && system.led ? " lit" : ""}`,
				el("div", "slot"),
				el("div", 0, el("b", 0, `${bay.name} `), bay.medium || "Empty", el("small", bay.next ? "next" : "", bay.next ? `Restart: ${bay.next}` : bay.size)),
				(bay.options || bay.eject) && el("div", "row",
					bay.eject && el("button", { type: "button", id: `${prefix}${bay.id}-eject`, ariaLabel: `Eject ${bay.id === "optical" ? bay.medium : bay.name}`, disabled: !bay.medium, onclick: bay.eject }, "Eject"),
					bay.options && el("select", { id: `${prefix}${bay.id}-select`, ariaLabel: `${bay.eject ? "Insert into" : "Change"} ${bay.name}`, disabled: !bay.options.length,
						onchange: (event) => bay.options.find(([, value]) => value === event.target.value)?.[2]() },
					el("option", { value: "", hidden: true }, bay.eject ? "Insert" : "Change"),
					bay.options.map(([label, value]) => el("option", { value }, label)))))));
	}
}

function row(device, detail, action, run) {
	return el("li", 0, el("i", `led ${device.connected ? "ok" : ""}`), el("span", 0, device.name, el("small", 0, detail)),
		el("button", {
			type: "button", className: action === "Ignore" ? "no" : "", ariaLabel: `${action} ${device.name}`,
			disabled: BUSY.includes(store.bluetooth.state) && store.bluetooth.state !== "scanning", onclick: () => run(device.address),
		}, action));
}
const radio = (method, url) => fetch(url, { method }).catch(() => null);

const views = {
	link(up) {
		$("link-led").className = `led ${up ? "ok" : "bad"}`;
		$("link").textContent = up ? "Up" : "Down";
		$("power").className = `led ${up ? "ok" : ""}`;
		$("main").inert = !up;
		$("console-input").disabled = !up;
		if (up) {
			$("console-log").textContent = "";
			ui.topic = "";
			local({});
			open();
		} else {
			release();
			unlatch();
		}
	},
	panels: tabs,
	status(data) {
		if (!data) {
			return;
		}
		const system = data.system;
		const minutes = Math.floor(data.uptime_ms / 60000);
		$("status-text").textContent = MODES[system.name] ?? "Guest";
		$("uptime").textContent = `${Math.floor(minutes / 1440)} d ${pad(Math.floor(minutes / 60) % 24)}:${pad(minutes % 60)}`;
		$("preboot").disabled = $("countdown").disabled = !("preboot" in system);
		$("preboot").ariaChecked = String(Boolean(system.preboot));
		if ("countdown" in system && document.activeElement !== $("countdown")) {
			$("countdown").value = system.countdown;
		}
		bays();
		const held = [system.cdrom, system.floppy?.source, system.attached].join();
		if (held !== ui.held && store.files) {
			ui.held = held;
			files();
		}
	},
	job(data) {
		ui.serial = data.serial;
		if (ui.job && data.serial !== ui.finished && data.state !== "running") {
			say(data.state === "done" ? ui.job : data.error, data.state !== "done");
			ui.job = null;
			open();
		}
	},
	log(text) {
		const log = $("console-log");
		log.textContent = (log.textContent + text.replaceAll("\r", "")).slice(-SCROLLBACK);
		if (ui.follow) {
			log.scrollTop = log.scrollHeight;
		}
	},
	wifi(data) {
		const joined = data.state === "joined";
		const joining = data.state === "joining";
		const offered = data.state === "setup" || data.state === "failed";
		$("wifi-button").hidden = data.state === "absent";
		$("wifi-button").replaceChildren(joined ? signal(data.signal) : icon("wifi", "Wi-Fi", [0, 1, 2]), joined ? data.ssid : joining ? `Joining ${data.ssid}` : "Setup");
		$("wifi-banner").hidden = !offered;
		$("wifi-banner-name").textContent = data.setup_network;
		$("wifi-title").replaceChildren(...(joined ? [signal(data.signal), data.ssid] : ["Wi-Fi"]));
		if (joined || joining || data.state === "failed") {
			$("wifi-state").textContent = joining ? `Joining ${data.ssid}` : data.error;
			$("wifi-state").classList.toggle("error", data.state === "failed");
		}
		$("wifi-details").replaceChildren(...facts(joined ? [["IP", data.address], ["Gateway", data.gateway], ["Signal", `${data.signal} dBm`], ["Channel", data.channel], ["MAC", data.mac]] : [["MAC", data.mac]]).flat());
		$("wifi-networks").hidden = $("wifi-scan").hidden = $("wifi-join").hidden = joined;
		$("wifi-forget").hidden = !joined;
		$("wifi-join").disabled = joining;
		views.networks(store.networks);
	},
	networks(list) {
		$("wifi-networks").replaceChildren(...list.map((network) => el("li", 0, el("label", 0,
			el("input", { type: "radio", name: "wifi-network", value: network.ssid, required: true, checked: network.ssid === ui.ssid,
				onchange: () => Object.assign(ui, { ssid: network.ssid }) && views.networks(list) }),
			el("span", 0, network.ssid), !network.secured && el("small", 0, "OPEN"), signal(network.signal)))));
		const network = list.find((entry) => entry.ssid === ui.ssid);
		const needed = store.wifi?.state !== "joined" && (!network || network.secured);
		$("wifi-secret").hidden = !needed;
		$("wifi-password").required = needed;
	},
	bluetooth(data) {
		const connected = data.paired.filter((device) => device.connected).length;
		const scanning = data.state === "scanning";
		ui.searched ||= scanning;
		$("bluetooth-button").hidden = false;
		$("bluetooth-button").replaceChildren(el("i", `led ${connected ? "ok" : ""}`),
			data.state === "absent" ? "Off" : `${connected} device${connected === 1 ? "" : "s"}`);
		$("bluetooth-state").textContent = data.sentence;
		$("bluetooth-state").classList.toggle("error", FAILED.includes(data.state));
		$("bluetooth-code").hidden = !data.code;
		$("bluetooth-code").textContent = data.code;
		$("bluetooth-compare").hidden = data.prompt !== "compare";
		$("bluetooth-lists").hidden = $("bluetooth-scan").hidden = data.state === "absent";
		$("bluetooth-scan").disabled = BUSY.includes(data.state);
		const show = (holder, rows, empty) => {
			const focused = holder.contains(document.activeElement) ? document.activeElement.ariaLabel : null;
			holder.replaceChildren(...(rows.length || !empty ? rows : [el("li", 0, el("span", 0, empty))]));
			focused && holder.querySelector(`[aria-label="${CSS.escape(focused)}"]`)?.focus();
		};
		show($("bluetooth-paired"), data.paired.map((device) => row(device,
			`${KINDS[device.kind]}, ${device.connected ? "connected" : "not connected"}${device.unreadable ? ", keys not readable" : ""}`,
			"Ignore", (address) => radio("DELETE", `/api/v1/bluetooth?address=${address}`))), "No device is paired.");
		show($("bluetooth-found"), data.found.map((device) => row(device,
			`${KINDS[device.kind]}${device.signal < 0 ? `, ${strength(device.signal).toLowerCase()}` : ""}`,
			"Pair", (address) => radio("POST", `/api/v1/bluetooth?address=${address}`))),
		scanning ? "Searching" : ui.searched ? "No device found." : "");
	},
};

const held = new Set();
const latched = new Map();
const pointer = { dx: 0, dy: 0, wheel: 0, buttons: 0, queued: false };
const key = (code, down) => {
	held[down ? "add" : "delete"](code);
	send("k", code, down ? 1 : 0);
};
const flush = () => {
	send("m", pointer.dx, pointer.dy, pointer.wheel, pointer.buttons);
	Object.assign(pointer, { dx: 0, dy: 0, wheel: 0, queued: false });
};
const move = (change) => {
	Object.assign(pointer, change);
	pointer.queued ||= Boolean(requestAnimationFrame(flush));
};
function unlatch() {
	for (const [code, button] of latched) {
		send("k", code, 0);
		button.ariaPressed = "false";
	}
	latched.clear();
}
function press(button, down) {
	const code = KEY_CODES[button.dataset.code];
	if (!LATCHING.test(button.dataset.code)) {
		send("k", code, down ? 1 : 0);
		down || unlatch();
	} else if (down) {
		const was = latched.delete(code);
		was || latched.set(code, button);
		send("k", code, was ? 0 : 1);
		button.ariaPressed = String(!was);
	}
}
function release() {
	if (!ui.captured) {
		return;
	}
	[...held].forEach((code) => key(code, false));
	if (pointer.buttons) {
		pointer.buttons = 0;
		flush();
	}
	document.pointerLockElement === $("screen") && document.exitPointerLock();
	local({ captured: false });
}
function capture() {
	if (socket.readyState !== WebSocket.OPEN) {
		return;
	}
	local({ captured: true });
	$("screen").focus();
	Promise.resolve($("screen").requestPointerLock?.()).catch(() => {});
}

let audio = null;
function sound(on) {
	audio?.stream.close();
	audio?.context.close();
	audio = null;
	if (on) {
		const context = new AudioContext();
		const stream = new WebSocket(`${location.protocol === "https:" ? "wss" : "ws"}://${location.host}/api/v1/sound`);
		let next = 0;
		stream.binaryType = "arraybuffer";
		stream.onmessage = (event) => {
			const now = context.currentTime;
			if (now < SOUND_SETTLE_S) {
				return;
			}
			const samples = new Int16Array(event.data);
			const buffer = context.createBuffer(2, samples.length / 2, SOUND_RATE);
			for (let channel = 0; channel < 2; channel++) {
				const out = buffer.getChannelData(channel);
				for (let frame = 0; frame < out.length; frame++) {
					out[frame] = samples[frame * 2 + channel] / 32768;
				}
			}
			if (next < now || next > now + SOUND_LAG_MAX_S) {
				next = now + SOUND_LEAD_S;
			}
			const source = context.createBufferSource();
			source.buffer = buffer;
			source.connect(context.destination);
			source.start(next);
			next += buffer.duration;
		};
		audio = { context, stream };
	}
	local({ sound: on });
}

$("keyboard").append(...KEYBOARD.map((line) => el("div", 0, line.split(" | ").map((part) => el("div", 0, part.split(" ").map((token) => {
	const [code, label, width] = token.split(":");
	const text = label ?? code.replace(/^(Key|Digit)/, "");
	const cell = code ? el("button", { type: "button", ariaLabel: text ? null : code, ariaPressed: LATCHING.test(code) ? "false" : null }, text) : el("span");
	cell.style.flexGrow = (code ? width : label) || 1;
	if (code) {
		cell.dataset.code = code;
		cell.onpointerdown = (event) => {
			cell.setPointerCapture(event.pointerId);
			press(cell, true);
		};
		cell.onlostpointercapture = () => press(cell, false);
		cell.onclick = (event) => {
			if (event.detail === 0) {
				press(cell, true);
				press(cell, false);
			}
		};
	}
	return cell;
}))))));

$("tabs").onkeydown = (event) => {
	const step = { ArrowRight: 1, ArrowLeft: -1 }[event.key];
	const list = [...$("tabs").children];
	if (step) {
		const next = list[(list.indexOf(document.activeElement) + step + list.length) % list.length];
		next.click();
		next.focus();
	}
};
$("refresh-picture").onclick = async () => {
	$("refresh-picture").disabled = true;
	let problem = "Could not capture";
	try {
		const reply = await fetch("/api/v1/screen.jpg", { cache: "no-store" });
		if (!reply.ok) {
			if (reply.status === 409) {
				problem = "Zip or unzip is running";
			}
			throw new Error(reply.statusText);
		}
		const picture = await createImageBitmap(await reply.blob());
		$("screen").width = picture.width;
		$("screen").height = picture.height;
		$("screen").getContext("2d").drawImage(picture, 0, 0);
		picture.close();
		const now = new Date();
		$("video").textContent = `${$("screen").width}×${$("screen").height}`;
		$("stamp").textContent = `Refreshed: ${clock(now)}:${pad(now.getSeconds())}`;
		$("no-signal").hidden = true;
	} catch {
		$("no-signal").textContent = problem;
		$("no-signal").hidden = false;
	} finally {
		$("refresh-picture").disabled = false;
	}
};
$("capture-button").onclick = () => (ui.captured ? release() : capture());
$("screen").onclick = () => ui.captured || capture();
$("screen").onblur = release;
$("screen").onkeydown = (event) => {
	if (!ui.captured) {
		if (event.key === "Enter") {
			capture();
			event.preventDefault();
		}
		return;
	}
	if (event.code === "KeyG" && event.ctrlKey && event.altKey) {
		release();
	} else if (KEY_CODES[event.code]) {
		key(KEY_CODES[event.code], true);
	}
	event.preventDefault();
};
$("screen").onkeyup = (event) => {
	if (ui.captured && KEY_CODES[event.code]) {
		key(KEY_CODES[event.code], false);
		event.preventDefault();
	}
};
$("screen").onmousemove = (event) => ui.captured && move({ dx: pointer.dx + event.movementX, dy: pointer.dy + event.movementY });
$("screen").onmousedown = $("screen").onmouseup = (event) => {
	if (ui.captured) {
		pointer.buttons = event.buttons & 7;
		flush();
		event.preventDefault();
	}
};
$("screen").oncontextmenu = (event) => ui.captured && event.preventDefault();
$("screen").addEventListener("wheel", (event) => {
	if (ui.captured) {
		move({ wheel: pointer.wheel + Math.sign(event.deltaY) });
		event.preventDefault();
	}
}, { passive: false });
document.onpointerlockchange = () => document.pointerLockElement === $("screen") || release();
$("reset-keys").onclick = () => [[29, 1], [56, 1], [111, 1], [111, 0], [56, 0], [29, 0]].forEach(([code, down]) => send("k", code, down));
$("keyboard-button").onclick = () => local({ keyboard: !ui.keyboard });
$("sound").onclick = () => sound(!ui.sound);
$("follow").onclick = () => local({ follow: !ui.follow });
$("preboot").onclick = () => send("c", "preboot", store.status.system.preboot ? "off" : "on");
$("countdown").onchange = (event) => event.target.checkValidity() && send("c", "countdown", event.target.value);

const lines = [];
let line = 0;
$("console-form").onsubmit = (event) => {
	event.preventDefault();
	const text = $("console-input").value.trim();
	if (text) {
		send("c", text);
		line = lines.push(text);
		$("console-input").value = "";
	}
};
$("console-input").onkeydown = (event) => {
	const step = { ArrowUp: -1, ArrowDown: 1 }[event.key];
	if (step && lines.length) {
		line = Math.max(0, Math.min(lines.length, line + step));
		$("console-input").value = lines[line] || "";
		event.preventDefault();
	}
};

$("upload-input").onchange = (event) => {
	upload([...event.target.files]);
	event.target.value = "";
};
$("files").onkeydown = (event) => {
	const entries = store.files.entries;
	const at = entries.findIndex((entry) => entry.name === ui.selected);
	const step = { ArrowUp: -1, ArrowDown: 1 }[event.key];
	if (step && entries.length) {
		local({ selected: entries[Math.max(0, Math.min(entries.length - 1, at + step))].name });
		event.preventDefault();
	} else if (event.key === "Enter" && OPEN[2](entries[at])) {
		OPEN[3](entries[at]);
	}
};
$("drop").ondragover = (event) => {
	event.preventDefault();
	$("drop").classList.add("over");
};
$("drop").ondragleave = () => $("drop").classList.remove("over");
$("drop").ondrop = (event) => {
	event.preventDefault();
	$("drop").classList.remove("over");
	writable() && upload([...event.dataTransfer.files]);
};

async function scan() {
	$("wifi-state").textContent = "Scanning";
	$("wifi-state").classList.remove("error");
	store.networks = await call("GET", "/api/v1/wifi/networks").then((reply) => reply.networks, () => []);
	$("wifi-state").textContent = store.networks.length ? "" : "No networks found";
	views.networks(store.networks);
}
$("wifi-button").onclick = $("wifi-banner-button").onclick = () => {
	$("wifi").showModal();
	store.wifi?.state === "joined" || scan();
};
$("wifi-close").onclick = () => $("wifi").close();
$("wifi-scan").onclick = scan;
$("wifi-forget").onclick = async () => {
	await fetch("/api/v1/wifi", { method: "DELETE" });
	scan();
};
$("wifi-form").onsubmit = async (event) => {
	event.preventDefault();
	const reply = await fetch(`/api/v1/wifi?ssid=${encodeURIComponent(ui.ssid)}`, { method: "POST", body: $("wifi-password").value });
	$("wifi-password").value = "";
	$("wifi-state").textContent = reply.ok ? "" : await reply.text();
	$("wifi-state").classList.toggle("error", !reply.ok);
};

const answer = (same) => `/api/v1/bluetooth/confirm?address=${store.bluetooth.target}&same=${same}`;
const reject = () => store.bluetooth?.prompt === "compare" && navigator.sendBeacon(answer("no"));
$("bluetooth-button").onclick = () => $("bluetooth").showModal();
$("bluetooth-close").onclick = () => $("bluetooth").close();
$("bluetooth-scan").onclick = () => radio("POST", "/api/v1/bluetooth/scan");
$("bluetooth-same").onclick = () => radio("POST", answer("yes"));
$("bluetooth-different").onclick = () => radio("POST", answer("no"));
$("bluetooth").onclose = reject;
window.onpagehide = reject;

tabs();
connect();
