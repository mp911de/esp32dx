package com.example.ai_gateway;

import java.io.IOException;
import java.io.OutputStream;
import java.net.Socket;
import java.nio.charset.Charset;
import java.nio.charset.StandardCharsets;
import java.util.Arrays;

import org.springframework.http.HttpHeaders;

final class Wire {

	static final Charset WINDOWS_1252 = Charset.forName("windows-1252");

	private Wire() {
	}

	static Reply post(int port, String json) throws IOException {
		byte[] body = json.getBytes(WINDOWS_1252);
		String head = "POST /v1/chat/completions HTTP/1.0\r\n" + "Host: localhost:" + port + "\r\n"
				+ "Connection: close\r\n" + "Content-Type: application/json; charset=windows-1252\r\n"
				+ "Content-Length: " + body.length + "\r\n\r\n";
		try (Socket socket = new Socket("localhost", port)) {
			socket.setSoTimeout(10_000);
			OutputStream out = socket.getOutputStream();
			out.write(head.getBytes(StandardCharsets.US_ASCII));
			out.write(body);
			out.flush();
			return Reply.parse(socket.getInputStream().readAllBytes());
		}
	}

	record Reply(int status, HttpHeaders headers, byte[] body) {

		static Reply parse(byte[] raw) {
			String text = new String(raw, StandardCharsets.ISO_8859_1);
			int end = text.indexOf("\r\n\r\n");
			String[] lines = text.substring(0, end).split("\r\n");
			HttpHeaders headers = new HttpHeaders();
			for (String line : Arrays.copyOfRange(lines, 1, lines.length)) {
				int colon = line.indexOf(':');
				headers.add(line.substring(0, colon).trim(), line.substring(colon + 1).trim());
			}
			int status = Integer.parseInt(lines[0].split(" ")[1]);
			return new Reply(status, headers, Arrays.copyOfRange(raw, end + 4, raw.length));
		}

	}

}
