"use strict";
window.mock = (receive) => {
	const MB = 1048576;
	const DAY = 1796000000;
	const file = (name, size, changed, hold) => ({ name, size, changed: DAY + changed, hold });
	const folder = (name, changed) => ({ name, dir: true, changed: DAY + changed });
	const tree = {
		"/": [
			folder("DOS", 100), folder("GAMES", 220), folder("WIN31", 520),
			file("BOOT.IMG", 1474560, 180000, "A:"), file("DOS622.IMG", 504 * MB, 180400, "C:"),
			file("WIN311.IMG", 1008 * MB, 1262000), file("WIN31CD.ISO", 312 * MB, 181000, "CD-ROM"),
			file("DRIVERS.ZIP", 4404019, 183000), file("NOTES.TXT", 2048, 1524000),
		],
		"/DOS": [file("DISK1.IMG", 1474560, 100), file("DISK2.IMG", 1474560, 160), file("DISK3.IMG", 1474560, 220)],
		"/GAMES": [folder("KEEN4", 300), file("GAMES.IMG", 64 * MB, 400)],
		"/GAMES/KEEN4": [file("KEEN4E.EXE", 105108, 300)],
		"/WIN31": [file("SETUP.EXE", 422080, 520)],
	};
	const floppies = [["/BOOT.IMG", "1.44 MB"], ["/DOS/DISK1.IMG", "1.44 MB"], ["/DOS/DISK2.IMG", "1.44 MB"], ["/DOS/DISK3.IMG", "1.44 MB"]];
	const disks = [["/DOS622.IMG", "504 MB"], ["/WIN311.IMG", "1008 MB"], ["/GAMES/GAMES.IMG", "64 MB"]];
	const discs = [["/WIN31CD.ISO", "312 MB"], ["/GAMES", "folder"], ["/WIN31", "folder"]];
	const drives = [
		{ id: "a", kind: "fd", name: "A:", medium: "BOOT.IMG", size: "1.44 MB", eject: true, options: floppies },
		{ id: "c", kind: "hd", name: "C:", medium: "DOS622.IMG", size: "504 MB", next: "", options: disks },
		{ id: "cd", kind: "cd", name: "CD-ROM", medium: "WIN31CD.ISO", size: "312 MB", eject: true, options: discs },
		{ id: "sd", kind: "sd", name: "SD", medium: "FAT32", size: "29.7 GB" },
	];
	const status = { mode: "Guest", uptime_s: 263520, video: "TEXT 80×25 720×400", preboot: false, countdown: 3 };
	const networks = [["homenet", -58, false], ["Werkstatt", -67, false], ["Gast", -74, true], ["FRITZ!Box 7590", -88, false]];
	const wifi = {
		state: "joined", ssid: "homenet", rssi: -58, setup_network: "esp386dx-setup", error: "", networks,
		facts: [["IP", "192.168.1.86"], ["MAC", "30:ED:A0:12:7C:44"], ["RSSI", "-58 dBm"], ["Channel", "6"]],
	};
	const bluetooth = {
		text: "", code: "",
		paired: [{ name: "Model M", kind: "Keyboard", address: "a1", connected: true }, { name: "MX Anywhere", kind: "Mouse", address: "a2" }],
		found: [{ name: "8BitDo Zero 2", kind: "Gamepad", address: "b1", rssi: -61 }, { name: "K380", kind: "Keyboard", address: "b2", rssi: -70 }],
	};
	const wave = (base, swing, speed, phase = 0) => Math.round(base + swing * Math.sin(tick * speed + phase) + swing * 0.4 * Math.sin(tick * speed * 3.1 + phase));
	const panels = {
		system: () => {
			const cpu = [wave(58, 22, 0.21), wave(24, 12, 0.13, 2)];
			const total = Math.round((cpu[0] + cpu[1]) / 2);
			return {
				meters: [
					{ title: "CPU", value: total, text: `${total} %`, series: [["CPU0", cpu[0]], ["CPU1", cpu[1]]] },
					{ title: "Memory", value: 61, text: "19.6 MB", series: [["PSRAM", wave(61, 2, 0.05)], ["Internal", wave(38, 3, 0.08, 1)]] },
				],
				facts: [
					{ title: "Guest", rows: [["Speed", `${(21 + cpu[0] / 100).toFixed(1)} MIPS`], ["Video", "58 fps"], ["Audio underruns", "0"], ["Disk read", "412 KB/s"], ["RAM", "16384 KB"]] },
					{ title: "Memory (KB)", rows: [["PSRAM total", "32768"], ["PSRAM free", "12712"], ["Internal free", "184"], ["Largest block", "112"], ["Min free", "96"]] },
					{ title: "Device", rows: [["Firmware", "0.9.2"], ["Chip", "ESP32-P4 r1.3"], ["Reset", "POWER_ON"], ["Temp", "47 °C"], ["SD bus", "40 MHz 4-bit"]] },
				],
				tables: [{
					title: "Tasks", cols: ["Task", "Core:n", "CPU:%", "Stack min:n", "Prio:n", "State"],
					rows: [["emulator", 0, cpu[0], 4112, 20, "RUNNING"], ["video", 1, 14, 2260, 18, "BLOCKED"], ["sound", 1, 6, 1804, 19, "BLOCKED"],
						["service", 1, 3, 3020, 5, "READY"], ["usb host", 1, 1, 1512, 10, "BLOCKED"], ["IDLE0", 0, 100 - cpu[0], 620, 0, "READY"]],
				}],
			};
		},
		bart: () => {
			const share = wave(71, 9, 0.11);
			return {
				meters: [{ title: "Translated", value: share, text: `${share} %`, series: [["Translated", share], ["Fast start", wave(88, 5, 0.07, 1)]] }],
				facts: [
					{ title: "Status", rows: [["Translated", `${share} %`], ["Interpreted", `${100 - share} %`], ["Activations", "18420 /s"], ["Fast starts", "96 %"], ["Slow starts", "4 %"]] },
					{ title: "Catalog", rows: [["On SD", "14"], ["Active", "3"], ["Candidate", "1"], ["Rejected", "2"], ["Functions", "412"]] },
					{ title: "Speed", rows: [["Guest", "21.4 MIPS"], ["Interpreter", "7.9 MIPS"], ["Gain", "2.7 ×"]] },
				],
				tables: [
					{
						title: "Modules", cols: ["Module", "Guest file", "Kind", "State", "Reason", "Activations/s:n", "Guest time:%"],
						rows: [["dos622-kernel", "IO.SYS", "DOS_KERNEL", "ACTIVE", "CHECKSUM_OK", 9120, 34], ["vga-bios", "ROM C000", "BIOS", "ACTIVE", "CHECKSUM_OK", 6240, 22],
							["himem", "HIMEM.SYS", "DRIVER", "ACTIVE", "CHECKSUM_OK", 3060, 15], ["win31-krnl386", "KRNL386.EXE", "WIN_KERNEL", "CANDIDATE", "SIGNATURE_MATCH", 0, 0],
							["emm386", "EMM386.EXE", "DRIVER", "IDLE", "NOT_LOADED", 0, 0]],
					},
					{
						title: "Exits", cols: ["Reason", "Exits/s:n", "Share:%!", "Top site", "Detail"],
						rows: [["UNTRANSLATED_TARGET", 2210, 41, "0070:1A42", "INT 21h AH=3Fh"], ["DEVICE_IO", 1480, 27, "C000:0B10", "OUT 3C4h"],
							["IRQ_CHECKPOINT", 960, 18, "0070:0412", "IRQ0"], ["IRQ_POLL", 540, 10, "0070:2F00", ""], ["PAGE_FAULT", 210, 4, "0117:4C22", ""]],
					},
					{
						title: "Interpreted hot spots", cols: ["Address", "Owner", "Instr/s:n", "Share:%!", "Reason"],
						rows: [["0A2C:0100", "COMMAND.COM", 412000, 19, "NO_MODULE"], ["0070:1A42", "IO.SYS", 266000, 12, "UNTRANSLATED_TARGET"], ["C000:0B10", "VGA BIOS", 148000, 7, "SELF_MODIFYING"]],
					},
				],
			};
		},
	};
	const subscribed = new Set();
	let tick = 0;
	let path = "/";
	let job = null;
	const emit = (t, d) => receive({ t, d: d && JSON.parse(JSON.stringify(d)) });
	const list = () => emit("files", { path, writable: true, used: 7.2 * 1024 * MB, total: 29.7 * 1024 * MB, entries: tree[path] || [] });
	const split = (full) => [full.slice(0, full.lastIndexOf("/")) || "/", full.slice(full.lastIndexOf("/") + 1)];
	const add = (full, entry) => {
		const [parent, name] = split(full);
		tree[parent] = [...tree[parent].filter((other) => other.name !== name), { ...entry, name, changed: Math.floor(Date.now() / 1000) }];
		list();
	};
	const commands = {
		sub: (topic) => {
			subscribed.add(topic);
			for (let past = 0; past < 120; past++) {
				tick++;
				emit(topic, panels[topic]());
			}
		},
		unsub: (topic) => subscribed.delete(topic),
		ls: (target) => {
			path = tree[target] ? target : path;
			list();
		},
		media: (rest) => {
			const [id, full] = rest.split(/ (.*)/);
			const bay = drives.find((other) => other.id === id);
			const [, name] = split(full);
			if (bay.next === undefined) {
				Object.assign(bay, { medium: name, size: bay.options.find(([option]) => option === full)[1] });
			} else {
				bay.next = name === bay.medium ? "" : name;
			}
			emit("drives", drives);
		},
		eject: (id) => {
			Object.assign(drives.find((bay) => bay.id === id), { medium: "", size: "" });
			emit("drives", drives);
		},
		mkdir: (full) => {
			tree[full] = [];
			add(full, { dir: true });
		},
		mkimg: (rest) => add(rest.split(" ")[0], { size: rest.split(" ")[1] * MB }),
		mv: (rest) => {
			const [from, to] = rest.split("\t");
			const entry = tree[path].find((other) => other.name === split(from)[1]);
			commands.rm(from);
			add(to, entry);
		},
		rm: (full) => {
			tree[path] = tree[path].filter((entry) => entry.name !== split(full)[1]);
			list();
		},
		zip: (full) => {
			job = { text: `ZIP ${split(full)[1]}`, done: 0, total: 530 };
		},
		unzip: (full) => {
			job = { text: `UNZIP ${split(full)[1]}`, done: 0, total: 212 };
		},
		cancel: () => emit("job", job = null),
		preboot: (value) => emit("status", Object.assign(status, { preboot: value === "on" })),
		countdown: (value) => emit("status", Object.assign(status, { countdown: Number(value) })),
		wifi: (rest) => {
			const [verb, detail] = rest.split(/ (.*)/);
			if (verb === "join") {
				Object.assign(wifi, { state: "joined", ssid: detail.split("\t")[0] });
			} else if (verb === "ignore") {
				wifi.state = "setup";
			}
			emit("wifi", wifi);
		},
		bt: (rest) => {
			const [verb, address] = rest.split(" ");
			if (verb === "pair") {
				bluetooth.code = "482 913";
				bluetooth.text = `Pairing ${bluetooth.found.find((unit) => unit.address === address).name}`;
			} else if (verb === "confirm") {
				Object.assign(bluetooth, { code: "", text: "" });
			} else if (verb === "ignore") {
				bluetooth.paired = bluetooth.paired.filter((unit) => unit.address !== address);
			}
			emit("bluetooth", bluetooth);
		},
		c: (text) => emit("log", `> ${text}\n${text === "help" ? "bt  countdown  eject  ls  media  preboot  status  wifi\n" : "ok\n"}`),
		k: () => {},
		m: () => {},
	};
	const send = (line) => {
		const [verb, rest = ""] = line.split(/ (.*)/s);
		window.sent.push(line);
		commands[verb](rest);
	};
	const picture = () => {
		const canvas = Object.assign(document.createElement("canvas"), { width: 720, height: 400 });
		const context = canvas.getContext("2d");
		context.fillRect(0, 0, 720, 400);
		context.fillStyle = "#aaa";
		context.font = "16px ui-monospace, Menlo, monospace";
		["Microsoft(R) MS-DOS(R) Version 6.22", "", "C:\\>dir /w", " Volume in drive C is DOS622", "", "[DOS]        [GAMES]      [WIN31]      AUTOEXEC.BAT CONFIG.SYS",
			"        2 file(s)          1,204 bytes", "", "C:\\>_"].forEach((text, row) => context.fillText(text, 8, 18 + row * 16));
		return createImageBitmap(canvas);
	};
	const scene = {
		offline: () => emit("link", false),
		captured: () => local({ captured: true }),
		keyboard: () => local({ keyboard: true }),
		job: () => emit("job", job = { text: "ZIP GAMES", done: 214, total: 530 }),
		wifi: () => document.getElementById("wifi-b").click(),
		setup: () => {
			wifi.state = "setup";
			scene.wifi();
			emit("wifi", wifi);
		},
		bt: () => {
			commands.bt("pair b1");
			document.getElementById("bt-b").click();
		},
		light: () => document.documentElement.style.colorScheme = "light",
		dark: () => document.documentElement.style.colorScheme = "dark",
	};
	window.sent = [];
	setTimeout(() => {
		emit("link", true);
		emit("status", status);
		emit("drives", drives);
		emit("wifi", wifi);
		emit("bluetooth", bluetooth);
		emit("log", "I (412) main: esp386dx 0.9.2\nI (430) storage: SD 29.7 GB FAT32\nI (1204) bart: 14 modules, 3 active\nI (1260) guest: boot C: DOS622.IMG\n");
		for (const word of location.hash.slice(1).split(",").filter(Boolean)) {
			(scene[word] || (() => local({ tab: word })))();
		}
	});
	setInterval(() => {
		tick++;
		status.uptime_s++;
		emit("status", status);
		subscribed.forEach((topic) => emit(topic, panels[topic]()));
		if (job) {
			job.done = Math.min(job.total, job.done + 9);
			emit("job", job.done < job.total ? job : job = null);
		}
	}, 1000);
	return { send, picture, put: async (full, { size }) => add(full, { size }) };
};
