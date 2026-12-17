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
const LATCHING = new Set(["ShiftLeft", "ShiftRight", "ControlLeft", "ControlRight", "AltLeft", "AltRight"]);
const RELEASE_HINT = "Ctrl+Alt+G releases keyboard and mouse.";
const CAPTURE_HINT = "Click the screen to control the Guest.";
const OFFLINE_HINT = "Connecting to the Device.";
const SOUND_RATE = 44100;
const SOUND_SETTLE_S = 0.2;
const SOUND_LEAD_S = 0.045;
const SOUND_LAG_MAX_S = 0.4;
const RETRY_MS = 1500;
const SCROLLBACK = 200000;
const JOB_POLL_MS = 400;
const FLOPPY_BYTES = 2949120;

const $ = (id) => document.getElementById(id);
const compare = (a, b) => (a < b ? -1 : a > b ? 1 : 0);
const byName = (a, b) => compare(b.type === "folder", a.type === "folder")
	|| compare(a.name.toLowerCase(), b.name.toLowerCase()) || compare(a.name, b.name);

function socket(path, onMessage, onState) {
	let ws = null;
	let stopped = false;
	const connect = () => {
		ws = new WebSocket(`${location.protocol === "https:" ? "wss" : "ws"}://${location.host}${path}`);
		ws.binaryType = "arraybuffer";
		ws.onopen = () => onState && onState(true);
		ws.onmessage = (event) => onMessage && onMessage(event.data);
		ws.onclose = () => {
			onState && onState(false);
			if (!stopped) {
				setTimeout(connect, RETRY_MS);
			}
		};
	};
	connect();
	return {
		send: (text) => ws.readyState === WebSocket.OPEN && ws.send(text),
		close: () => {
			stopped = true;
			ws.close();
		},
	};
}

function tabs() {
	const list = [...document.querySelectorAll('[role="tab"]')];
	const select = (tab) => {
		for (const other of list) {
			const selected = other === tab;
			other.setAttribute("aria-selected", String(selected));
			other.tabIndex = selected ? 0 : -1;
			$(other.getAttribute("aria-controls")).hidden = !selected;
		}
		tab.focus();
		if (tab.id === "tab-files") {
			explorer.open(explorer.path);
		}
	};
	for (const tab of list) {
		tab.addEventListener("click", () => select(tab));
		tab.addEventListener("keydown", (event) => {
			const step = { ArrowRight: 1, ArrowLeft: -1 }[event.key];
			if (step) {
				select(list[(list.indexOf(tab) + step + list.length) % list.length]);
			}
		});
	}
}

function desktop() {
	const screen = $("screen");
	const context = screen.getContext("2d");
	const held = new Set();
	let captured = false;
	let buttons = 0;
	let dx = 0;
	let dy = 0;
	let wheel = 0;
	let scheduled = false;

	const refresh = $("refresh-picture");
	refresh.addEventListener("click", async () => {
		refresh.disabled = true;
		try {
			const response = await fetch("/api/v1/screen.jpg", { cache: "no-store" });
			if (!response.ok) {
				throw new Error(response.statusText);
			}
			const picture = await createImageBitmap(await response.blob());
			screen.width = picture.width;
			screen.height = picture.height;
			context.drawImage(picture, 0, 0);
			picture.close();
			$("no-signal").hidden = true;
		} catch {
			$("no-signal").textContent = "Could not capture the screen. Try again.";
			$("no-signal").hidden = false;
		} finally {
			refresh.disabled = false;
		}
	});

	let linked = false;
	const latched = new Map();
	const input = socket("/api/v1/input", null, (open) => {
		linked = open;
		$("link").classList.toggle("on", open);
		release();
		unlatch();
		$("capture-hint").textContent = open ? CAPTURE_HINT : OFFLINE_HINT;
	});

	const key = (code, down) => {
		if (down) {
			held.add(code);
		} else {
			held.delete(code);
		}
		input.send(`k ${code} ${down ? 1 : 0}`);
	};

	function unlatch() {
		for (const [code, button] of latched) {
			input.send(`k ${code} 0`);
			button.setAttribute("aria-pressed", "false");
		}
		latched.clear();
	}
	const press = (button, down) => {
		const code = KEY_CODES[button.dataset.code];
		if (!linked) {
			return;
		}
		if (!LATCHING.has(button.dataset.code)) {
			input.send(`k ${code} ${down ? 1 : 0}`);
			if (!down) {
				unlatch();
			}
		} else if (down) {
			const was = latched.delete(code);
			if (!was) {
				latched.set(code, button);
			}
			input.send(`k ${code} ${was ? 0 : 1}`);
			button.setAttribute("aria-pressed", String(!was));
		}
	};
	for (const line of KEYBOARD) {
		const row = document.createElement("div");
		for (const part of line.split(" | ")) {
			const block = document.createElement("div");
			for (const token of part.split(" ")) {
				const [code, label, width] = token.split(":");
				const cell = document.createElement(code ? "button" : "span");
				cell.style.flexGrow = (code ? width : label) || 1;
				if (code) {
					cell.type = "button";
					cell.dataset.code = code;
					cell.textContent = label ?? code.replace(/^(Key|Digit)/, "");
					if (!cell.textContent) {
						cell.setAttribute("aria-label", code);
					}
					if (LATCHING.has(code)) {
						cell.setAttribute("aria-pressed", "false");
					}
					cell.addEventListener("pointerdown", (event) => {
						cell.setPointerCapture(event.pointerId);
						press(cell, true);
					});
					cell.addEventListener("lostpointercapture", () => press(cell, false));
					cell.addEventListener("click", (event) => {
						if (event.detail === 0) {
							press(cell, true);
							press(cell, false);
						}
					});
				}
				block.append(cell);
			}
			row.append(block);
		}
		$("keyboard").append(row);
	}

	const flush = () => {
		scheduled = false;
		input.send(`m ${dx} ${dy} ${wheel} ${buttons}`);
		dx = dy = wheel = 0;
	};
	const pointer = () => {
		if (!scheduled) {
			scheduled = true;
			requestAnimationFrame(flush);
		}
	};

	function release() {
		if (!captured) {
			return;
		}
		captured = false;
		for (const code of [...held]) {
			key(code, false);
		}
		if (buttons) {
			buttons = 0;
			flush();
		}
		screen.classList.remove("captured");
		$("capture-hint").textContent = CAPTURE_HINT;
		if (document.pointerLockElement === screen) {
			document.exitPointerLock();
		}
	}
	const capture = () => {
		if (!linked) {
			return;
		}
		captured = true;
		screen.classList.add("captured");
		$("capture-hint").textContent = RELEASE_HINT;
		screen.focus();
		if (screen.requestPointerLock) {
			Promise.resolve(screen.requestPointerLock()).catch(() => {});
		}
	};

	screen.addEventListener("click", () => captured || capture());
	screen.addEventListener("blur", release);
	document.addEventListener("pointerlockchange", () => {
		if (document.pointerLockElement !== screen && captured) {
			release();
		}
	});
	screen.addEventListener("keydown", (event) => {
		if (!captured) {
			if (event.key === "Enter") {
				capture();
				event.preventDefault();
			}
			return;
		}
		if (event.code === "KeyG" && event.ctrlKey && event.altKey) {
			release();
			event.preventDefault();
			return;
		}
		const code = KEY_CODES[event.code];
		if (code) {
			key(code, true);
		}
		event.preventDefault();
	});
	screen.addEventListener("keyup", (event) => {
		const code = KEY_CODES[event.code];
		if (captured && code) {
			key(code, false);
			event.preventDefault();
		}
	});
	screen.addEventListener("mousemove", (event) => {
		if (captured) {
			dx += event.movementX;
			dy += event.movementY;
			pointer();
		}
	});
	const button = (event) => {
		if (captured) {
			buttons = event.buttons & 7;
			flush();
			event.preventDefault();
		}
	};
	screen.addEventListener("mousedown", button);
	screen.addEventListener("mouseup", button);
	screen.addEventListener("contextmenu", (event) => captured && event.preventDefault());
	screen.addEventListener("wheel", (event) => {
		if (captured) {
			wheel += Math.sign(event.deltaY);
			pointer();
			event.preventDefault();
		}
	}, { passive: false });

	for (const control of document.querySelectorAll("[data-keys]")) {
		control.addEventListener("click", () => {
			for (const code of control.dataset.keys.split(",").map(Number)) {
				input.send(`k ${Math.abs(code)} ${code > 0 ? 1 : 0}`);
			}
		});
	}
}

function sound() {
	const button = $("sound");
	let context = null;
	let stream = null;
	let next = 0;
	const play = (data) => {
		const now = context.currentTime;
		if (now < SOUND_SETTLE_S) {
			return;
		}
		const samples = new Int16Array(data);
		const frames = samples.length / 2;
		const buffer = context.createBuffer(2, frames, SOUND_RATE);
		for (let channel = 0; channel < 2; channel++) {
			const out = buffer.getChannelData(channel);
			for (let frame = 0; frame < frames; frame++) {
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
	button.addEventListener("click", () => {
		if (context) {
			stream.close();
			context.close();
			context = null;
		} else {
			context = new AudioContext();
			next = 0;
			stream = socket("/api/v1/sound", play);
		}
		button.setAttribute("aria-pressed", String(context !== null));
	});
}

function debugConsole() {
	const log = $("console-log");
	const field = $("console-input");
	const decoder = new TextDecoder();
	const history = [];
	let position = 0;
	const stream = socket("/api/v1/console", (data) => {
		const follow = log.scrollHeight - log.scrollTop - log.clientHeight < 40;
		log.textContent = (log.textContent + decoder.decode(data, { stream: true }).replaceAll("\r", "")).slice(-SCROLLBACK);
		if (follow) {
			log.scrollTop = log.scrollHeight;
		}
	}, (open) => {
		field.disabled = !open;
		if (open) {
			log.textContent = "";
		}
	});
	$("preboot").addEventListener("change", (event) => stream.send(`preboot ${event.target.checked ? "on" : "off"}`));
	$("countdown").addEventListener("change", (event) => event.target.checkValidity() && stream.send(`countdown ${event.target.value}`));
	$("console-form").addEventListener("submit", (event) => {
		event.preventDefault();
		const line = field.value.trim();
		if (line) {
			stream.send(line);
			history.push(line);
			position = history.length;
			field.value = "";
		}
	});
	field.addEventListener("keydown", (event) => {
		const step = { ArrowUp: -1, ArrowDown: 1 }[event.key];
		if (step && history.length) {
			position = Math.max(0, Math.min(history.length, position + step));
			field.value = history[position] || "";
			event.preventDefault();
		}
	});
}

async function status() {
	try {
		const reply = await fetch("/api/v1/status");
		const state = await reply.json();
		const minutes = Math.floor(state.uptime_ms / 60000);
		const name = ({ diagnostics: "Diagnostics", recovery: "Recovery" })[state.system.name] ?? "Guest";
		for (const [id, value] of [["preboot", "checked"], ["countdown", "value"]]) {
			const field = $(id);
			field.disabled = !(id in state.system);
			if (!field.disabled && document.activeElement !== field) {
				field[value] = state.system[id];
			}
		}
		$("status-text").textContent = `${name}, up ${minutes < 1 ? "under a minute" : `${minutes} min`}`;
	} catch {
		$("status-text").textContent = "Not reachable";
		$("link").classList.remove("on");
	}
}

function ask(title, fields, action) {
	const dialog = $("ask");
	$("ask-title").textContent = title;
	$("ask-ok").textContent = action;
	const holder = $("ask-fields");
	holder.replaceChildren();
	const inputs = {};
	for (const field of fields) {
		if (field.text) {
			const paragraph = document.createElement("p");
			paragraph.textContent = field.text;
			holder.append(paragraph);
			continue;
		}
		const label = document.createElement("label");
		label.textContent = field.label;
		const input = document.createElement("input");
		input.type = field.type || "text";
		input.value = field.value ?? "";
		input.required = true;
		for (const [name, value] of Object.entries(field.attributes || {})) {
			input.setAttribute(name, value);
		}
		input.id = `ask-${field.name}`;
		label.htmlFor = input.id;
		holder.append(label, input);
		inputs[field.name] = input;
	}
	return new Promise((resolve) => {
		dialog.addEventListener("close", () => {
			const values = Object.fromEntries(Object.entries(inputs).map(([name, input]) => [name, input.value.trim()]));
			resolve(dialog.returnValue === "ok" ? values : null);
		}, { once: true });
		dialog.returnValue = "cancel";
		dialog.showModal();
	});
}

const explorer = {
	path: "/",
	active: "",
	cdrom: "",
	inside: "",
	writable: true,

	say(text, error = false) {
		$("files-message").textContent = text;
		$("files-message").classList.toggle("error", error);
	},

	async call(method, url, body) {
		const reply = await fetch(url, { method, body });
		if (!reply.ok) {
			throw new Error((await reply.text()) || `The Device answered ${reply.status}.`);
		}
		return reply.json();
	},

	join(name) {
		return `${this.path === "/" ? "" : this.path}/${name}`;
	},

	route(suffix = "") {
		return `/api/v1/${this.inside ? "image" : "files"}${suffix}`;
	},

	query(key, path) {
		const image = this.inside ? `image=${encodeURIComponent(this.inside)}&` : "";
		return `${image}${key}=${encodeURIComponent(path)}`;
	},

	held(path) {
		return this.cdrom !== "" && (path === this.cdrom || path.startsWith(`${this.cdrom}/`));
	},

	choose(select, options, value) {
		select.replaceChildren(...options.map(([label, target]) => new Option(label, target)));
		select.value = value;
	},

	when(modified) {
		const date = new Date(typeof modified === "number" ? modified * 1000 : modified);
		return modified && !Number.isNaN(date.getTime()) ? date.toLocaleString() : "";
	},

	wall(milliseconds) {
		return Math.floor(milliseconds / 1000) - new Date(milliseconds).getTimezoneOffset() * 60;
	},

	kept(verb, name, reply) {
		return reply.name && reply.name !== name ? `${verb} ${name} as ${reply.name}.` : `${verb} ${name}.`;
	},

	size(bytes) {
		if (bytes < 1024) {
			return `${bytes} B`;
		}
		const units = ["KB", "MB", "GB"];
		let value = bytes / 1024;
		let unit = 0;
		while (value >= 1024 && unit < units.length - 1) {
			value /= 1024;
			unit++;
		}
		return `${value.toFixed(value < 10 ? 1 : 0)} ${units[unit]}`;
	},

	async open(path, image = this.inside) {
		const before = this.inside;
		this.inside = image;
		try {
			const listing = await this.call("GET", `${this.route()}?${this.query("path", path)}`);
			const images = await this.call("GET", "/api/v1/images");
			const discs = await this.call("GET", "/api/v1/files?path=%2Fdiscs");
			this.cdrom = (await this.call("GET", "/api/v1/status")).system.cdrom || "";
			this.path = image ? path : listing.path;
			this.writable = image ? listing.writable : !this.held(this.path);
			this.active = images.active;
			this.choose($("disk-select"), [...(this.active ? [] : [["None", ""]]),
				...images.images.sort(byName).map((entry) => [entry.name, entry.name])], this.active);
			const offered = discs.entries.sort(byName).filter((entry) => entry.type === "folder" || /\.iso$/i.test(entry.name))
				.map((entry) => [entry.name, `/discs/${entry.name}`]);
			this.choose($("disc-select"), [["Empty", ""], ...offered,
				...(this.cdrom && !offered.some(([, target]) => target === this.cdrom) ? [[this.cdrom, this.cdrom]] : [])],
			this.cdrom);
			this.render(listing.entries.sort(byName));
		} catch (error) {
			this.inside = before;
			this.say(error.message, true);
		}
	},

	crumbs() {
		const holder = $("crumbs");
		holder.replaceChildren();
		const add = (label, target, image) => {
			if (holder.children.length > 0) {
				const separator = document.createElement("span");
				separator.textContent = "/";
				holder.append(separator);
			}
			const button = document.createElement("button");
			button.type = "button";
			button.textContent = label;
			button.addEventListener("click", () => this.open(target, image));
			holder.append(button);
		};
		const walk = (path, image, last) => {
			const parts = path.split("/").filter(Boolean);
			parts.forEach((part, index) => {
				const target = `/${parts.slice(0, index + 1).join("/")}`;
				if (last && index === parts.length - 1) {
					add(part, "/", last);
				} else {
					add(part, target, image);
				}
			});
		};
		add("Storage", "/", "");
		walk(this.inside || this.path, "", this.inside);
		if (this.inside) {
			walk(this.path, this.inside, "");
		}
	},

	render(entries) {
		this.crumbs();
		$("files-note").hidden = this.writable;
		$("upload-button").disabled = !this.writable;
		$("folder-button").disabled = !this.writable;
		$("image-button").hidden = this.inside !== "";
		const body = $("files").tBodies[0];
		body.replaceChildren();
		$("files-empty").hidden = entries.length > 0;
		$("files").hidden = entries.length === 0;
		for (const entry of entries) {
			const row = body.insertRow();
			const name = row.insertCell();
			name.className = "name";
			const full = this.join(entry.name);
			if (entry.type === "folder") {
				const open = document.createElement("button");
				open.type = "button";
				open.textContent = `${entry.name}/`;
				open.setAttribute("aria-label", `Open ${entry.name}`);
				open.addEventListener("click", () => this.open(full));
				name.append(open);
			} else {
				name.textContent = entry.name;
			}
			const isImage = !this.inside && this.path === "/images" && entry.name.endsWith(".img");
			if (isImage && entry.name === this.active) {
				const badge = document.createElement("span");
				badge.className = "badge";
				badge.textContent = "Hard disk";
				name.append(badge);
			}
			const locked = !this.inside && full === this.cdrom;
			if (locked) {
				const badge = document.createElement("span");
				badge.className = "badge";
				badge.textContent = "CD-ROM";
				name.append(badge);
			}
			const size = row.insertCell();
			size.className = "number";
			size.textContent = entry.type === "file" ? this.size(entry.size) : "";
			row.insertCell().textContent = this.when(entry.modified);
			const actions = row.insertCell();
			actions.className = "row-actions";
			const action = (label, run, danger) => {
				const button = document.createElement("button");
				button.type = "button";
				button.textContent = label;
				button.setAttribute("aria-label", `${label} ${entry.name}`);
				if (danger) {
					button.className = "danger";
				}
				button.addEventListener("click", run);
				actions.append(button);
			};
			const lower = entry.name.toLowerCase();
			const kind = this.inside ? "" : entry.type === "folder" ? "folder" : lower.slice(lower.lastIndexOf("."));
			if (kind === "folder") {
				action("Zip", () => this.job("files/zip", full, `Zipping ${entry.name}`, `Zipped ${entry.name}.`));
			} else if (kind === ".zip") {
				action("Unzip", () => this.job("files/unzip", full, `Unzipping ${entry.name}`, `Unzipped ${entry.name}.`));
			} else if (kind === ".img") {
				action("Open", () => this.open("/", full));
				if (entry.size <= FLOPPY_BYTES) {
					action("Insert", () => this.insert("floppy", full, `${entry.name} is in drive A:.`));
				}
			}
			if (entry.type === "file") {
				const link = document.createElement("a");
				link.href = `${this.route("/content")}?${this.query("path", full)}`;
				link.download = entry.name;
				link.textContent = "Download";
				link.setAttribute("aria-label", `Download ${entry.name}`);
				actions.append(link);
			}
			if (this.writable && !locked) {
				action("Rename", () => this.rename(entry.name));
				action("Delete", () => this.remove(entry), true);
			}
		}
	},

	async run(done, work) {
		try {
			const reply = await work();
			this.say(typeof done === "function" ? done(reply) : done);
		} catch (error) {
			this.say(error.message, true);
		}
		await this.open(this.path);
	},

	async insert(drive, path, done) {
		await this.run(done, () =>
			this.call("POST", `/api/v1/guest/media?drive=${drive}${path ? `&path=${encodeURIComponent(path)}` : ""}`));
	},

	async job(route, path, doing, done) {
		this.say(doing);
		try {
			let state = await this.call("POST", `/api/v1/${route}?path=${encodeURIComponent(path)}`);
			while (state.state === "running") {
				await new Promise((resolve) => setTimeout(resolve, JOB_POLL_MS));
				state = await this.call("GET", "/api/v1/files/job");
			}
			this.say(state.state === "done" ? done : state.error, state.state !== "done");
		} catch (error) {
			this.say(error.message, true);
		}
		await this.open(this.path);
	},

	async upload(files) {
		for (const file of files) {
			this.say(`Uploading ${file.name}`);
			await this.run((reply) => this.kept("Uploaded", file.name, reply), () =>
				this.call("PUT", `${this.route("/content")}?${this.query("path", this.join(file.name))}&wall_time=${this.wall(file.lastModified)}`, file));
		}
	},

	async folder() {
		const values = await ask("New folder", [{ name: "name", label: "Name" }], "Create");
		if (values) {
			await this.run((reply) => this.kept("Created", values.name, reply), () =>
				this.call("POST", `${this.route("/folder")}?${this.query("path", this.join(values.name))}&wall_time=${this.wall(Date.now())}`));
		}
	},

	async image() {
		const values = await ask("New Disk image", [
			{ name: "name", label: "File name", value: "disk.img", attributes: { pattern: "[A-Za-z0-9._-]+\\.img" } },
			{ name: "size", label: "Size in MB", type: "number", value: "64", attributes: { min: 1, max: 2047 } },
			{ text: "Blank. Partition and format it in the Guest." },
		], "Create");
		if (values) {
			await this.run(`Created ${values.name}.`, () =>
				this.call("POST", `/api/v1/images?name=${encodeURIComponent(values.name)}&size_mb=${values.size}`));
			if (this.path !== "/images") {
				await this.open("/images");
			}
		}
	},

	async activate(name) {
		await this.run(`${name} starts with the next Guest restart.`, () =>
			this.call("POST", `/api/v1/images/active?name=${encodeURIComponent(name)}`));
	},

	async rename(name) {
		const values = await ask(`Rename ${name}`, [{ name: "name", label: "New name", value: name }], "Rename");
		if (values && values.name !== name) {
			await this.run((reply) => `Renamed to ${reply.name || values.name}.`, () =>
				this.call("POST", `${this.route("/move")}?${this.query("from", this.join(name))}&to=${encodeURIComponent(this.join(values.name))}`));
		}
	},

	async remove(entry) {
		const values = await ask(`Delete ${entry.name}?`, [{ text: "This cannot be undone." }], "Delete");
		if (values) {
			await this.run(`Deleted ${entry.name}.`, () =>
				this.call("DELETE", `${this.route()}?${this.query("path", this.join(entry.name))}`));
		}
	},

	start() {
		$("upload-button").addEventListener("click", () => $("upload-input").click());
		$("upload-input").addEventListener("change", (event) => {
			this.upload([...event.target.files]);
			event.target.value = "";
		});
		$("folder-button").addEventListener("click", () => this.folder());
		$("image-button").addEventListener("click", () => this.image());
		$("disk-select").addEventListener("change", (event) => event.target.value && this.activate(event.target.value));
		$("disc-select").addEventListener("change", (event) => {
			const disc = event.target.value;
			this.insert("cdrom", disc, disc ? `${disc.split("/").pop()} is in the CD-ROM drive.` : "The CD-ROM drive is empty.");
		});
		const drop = $("drop");
		drop.addEventListener("dragover", (event) => {
			event.preventDefault();
			drop.classList.add("over");
		});
		drop.addEventListener("dragleave", () => drop.classList.remove("over"));
		drop.addEventListener("drop", (event) => {
			event.preventDefault();
			drop.classList.remove("over");
			if (this.writable) {
				this.upload([...event.dataTransfer.files]);
			}
		});
	},
};

const wifi = {
	state: null,
	chosen: "",
	timer: 0,

	say(text, error = false) {
		$("wifi-message").textContent = text;
		$("wifi-state").classList.toggle("error", error);
	},

	strength(signal) {
		return signal >= -60 ? "Strong" : signal >= -72 ? "Good" : "Weak";
	},

	async refresh() {
		try {
			this.state = await (await fetch("/api/v1/wifi")).json();
		} catch {
			return;
		}
		const state = this.state;
		const button = $("wifi-button");
		const offered = state.state === "setup" || state.state === "failed";
		button.hidden = offered || state.state === "absent";
		button.textContent = state.state === "joined" ? `Wi-Fi ${state.ssid}` : `Joining ${state.ssid}`;
		$("wifi-banner").hidden = !offered;
		$("wifi-banner-name").textContent = state.setup_network;
		const joined = state.state === "joined";
		const joining = state.state === "joining";
		$("wifi-details").hidden = !joined;
		$("wifi-choice").hidden = joined;
		$("wifi-forget").hidden = !joined;
		$("wifi-join").hidden = joined;
		$("wifi-join").disabled = joining;
		this.secret();
		if (joined) {
			this.say("");
			$("wifi-ssid").textContent = state.ssid;
			$("wifi-address").textContent = state.address;
		} else if (joining) {
			this.say(`Joining ${state.ssid}`);
		} else if (state.state === "failed") {
			this.say(state.error, true);
		} else if (this.state.state === "setup" && !$("wifi-state").classList.contains("error")) {
			this.say("Select a network");
		}
		clearTimeout(this.timer);
		if (joining) {
			this.timer = setTimeout(() => this.refresh(), 500);
		}
	},

	secret() {
		const network = this.networks?.find((entry) => entry.ssid === this.chosen);
		const needed = this.state?.state !== "joined" && (!network || network.secured);
		$("wifi-secret").hidden = !needed;
		$("wifi-password").required = needed;
	},

	async scan() {
		const holder = $("wifi-networks");
		const waiting = document.createElement("p");
		waiting.textContent = "Scanning";
		holder.replaceChildren(waiting);
		try {
			this.networks = (await (await fetch("/api/v1/wifi/networks")).json()).networks;
		} catch {
			this.networks = [];
		}
		holder.replaceChildren();
		if (!this.networks.length) {
			const none = document.createElement("p");
			none.textContent = "No networks found";
			holder.append(none);
		}
		for (const network of this.networks) {
			const label = document.createElement("label");
			const radio = document.createElement("input");
			radio.type = "radio";
			radio.name = "wifi-network";
			radio.value = network.ssid;
			radio.required = true;
			radio.checked = network.ssid === this.chosen;
			radio.addEventListener("change", () => {
				this.chosen = network.ssid;
				this.secret();
			});
			const name = document.createElement("span");
			name.textContent = network.ssid;
			const detail = document.createElement("span");
			detail.className = "detail";
			detail.textContent = `${this.strength(network.signal)}${network.secured ? "" : ", open"}`;
			label.append(radio, name, detail);
			holder.append(label);
		}
		this.secret();
	},

	open() {
		$("wifi").showModal();
		this.refresh();
		if (this.state?.state !== "joined") {
			this.scan();
		}
	},

	async join() {
		const reply = await fetch(`/api/v1/wifi?ssid=${encodeURIComponent(this.chosen)}`,
			{ method: "POST", body: $("wifi-password").value });
		$("wifi-password").value = "";
		if (!reply.ok) {
			this.say(await reply.text(), true);
			return;
		}
		$("wifi-state").classList.remove("error");
		await this.refresh();
	},

	async forget() {
		await fetch("/api/v1/wifi", { method: "DELETE" });
		$("wifi-state").classList.remove("error");
		await this.refresh();
		this.scan();
	},

	start() {
		$("wifi-button").addEventListener("click", () => this.open());
		$("wifi-banner-button").addEventListener("click", () => this.open());
		$("wifi-close").addEventListener("click", () => $("wifi").close());
		$("wifi-scan").addEventListener("click", () => this.scan());
		$("wifi-forget").addEventListener("click", () => this.forget());
		$("wifi-form").addEventListener("submit", (event) => {
			event.preventDefault();
			this.join();
		});
		this.refresh();
		setInterval(() => this.refresh(), 5000);
	},
};

const bluetooth = {
	state: null,
	timer: 0,
	searched: false,
	kinds: { keyboard: "Keyboard", mouse: "Mouse", other: "Other device" },
	busy: new Set(["starting", "scanning", "pairing"]),
	failed: new Set(["lost", "silent", "refused", "wrong_code", "timeout", "gone"]),

	row(device, detail, action, run) {
		const item = document.createElement("li");
		const name = document.createElement("span");
		name.className = "name";
		name.textContent = device.name;
		const quiet = document.createElement("span");
		quiet.className = "detail";
		quiet.textContent = detail;
		item.append(name, quiet);
		if (action) {
			const button = document.createElement("button");
			button.type = "button";
			button.textContent = action;
			button.setAttribute("aria-label", `${action} ${device.name}`);
			button.disabled = this.busy.has(this.state.state) && this.state.state !== "scanning";
			button.addEventListener("click", () => run(device.address));
			item.append(button);
		}
		return item;
	},

	show(holder, rows, empty) {
		const focused = holder.contains(document.activeElement) ? document.activeElement.getAttribute("aria-label") : null;
		if (!rows.length && empty) {
			const item = document.createElement("li");
			const note = document.createElement("p");
			note.textContent = empty;
			item.append(note);
			rows = [item];
		}
		holder.replaceChildren(...rows);
		if (focused) {
			holder.querySelector(`[aria-label="${CSS.escape(focused)}"]`)?.focus();
		}
	},

	async refresh() {
		try {
			const reply = await fetch("/api/v1/bluetooth");
			if (!reply.ok) {
				throw new Error(reply.statusText);
			}
			this.state = await reply.json();
		} catch {
			this.later();
			return;
		}
		const state = this.state;
		const absent = state.state === "absent";
		const scanning = state.state === "scanning";
		this.searched ||= scanning;
		$("bluetooth-state").textContent = state.sentence;
		$("bluetooth-state").classList.toggle("error", this.failed.has(state.state));
		$("bluetooth-code").hidden = !state.code;
		$("bluetooth-code").textContent = state.code;
		$("bluetooth-compare").hidden = state.prompt !== "compare";
		$("bluetooth-lists").hidden = absent;
		$("bluetooth-scan").hidden = absent;
		$("bluetooth-scan").disabled = this.busy.has(state.state);
		this.show($("bluetooth-paired"), state.paired.map((device) => this.row(device,
			`${this.kinds[device.kind]}, ${device.connected ? "connected" : "not connected"}${device.unreadable ? ", keys not readable" : ""}`,
			"Forget", (address) => this.act("DELETE", `/api/v1/bluetooth?address=${address}`))), "No device is paired.");
		this.show($("bluetooth-found"), state.found.map((device) => this.row(device,
			`${this.kinds[device.kind]}${device.signal < 0 ? `, ${wifi.strength(device.signal).toLowerCase()}` : ""}`,
			"Pair", (address) => this.act("POST", `/api/v1/bluetooth?address=${address}`))),
			scanning ? "Searching" : this.searched ? "No device found." : "");
		this.later();
	},

	later() {
		clearTimeout(this.timer);
		if ($("bluetooth").open) {
			this.timer = setTimeout(() => this.refresh(), this.busy.has(this.state?.state) ? 700 : 5000);
		}
	},

	async act(method, url) {
		await fetch(url, { method }).catch(() => null);
		await this.refresh();
	},

	start() {
		$("bluetooth-button").addEventListener("click", async () => {
			await this.refresh();
			$("bluetooth").showModal();
			this.later();
		});
		$("bluetooth-button").hidden = false;
		$("bluetooth-close").addEventListener("click", () => $("bluetooth").close());
		$("bluetooth-scan").addEventListener("click", () => this.act("POST", "/api/v1/bluetooth/scan"));
		for (const [id, same] of [["bluetooth-same", "yes"], ["bluetooth-different", "no"]]) {
			$(id).addEventListener("click", () =>
				this.act("POST", `/api/v1/bluetooth/confirm?address=${this.state.target}&same=${same}`));
		}
		const reject = () => {
			if (this.state?.prompt === "compare") {
				navigator.sendBeacon(`/api/v1/bluetooth/confirm?address=${this.state.target}&same=no`);
			}
		};
		$("bluetooth").addEventListener("close", () => {
			clearTimeout(this.timer);
			reject();
		});
		window.addEventListener("pagehide", reject);
	},
};

tabs();
desktop();
sound();
debugConsole();
explorer.start();
wifi.start();
bluetooth.start();
status();
setInterval(status, 5000);
