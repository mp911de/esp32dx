package com.example.ai_gateway;

import java.io.IOException;
import java.util.HexFormat;
import java.util.List;

import com.anthropic.core.JsonValue;
import com.anthropic.core.http.Headers;
import com.anthropic.errors.AnthropicIoException;
import com.anthropic.errors.UnauthorizedException;
import org.junit.jupiter.api.BeforeEach;
import org.junit.jupiter.api.Test;
import org.junit.jupiter.params.ParameterizedTest;
import org.junit.jupiter.params.provider.ValueSource;
import org.mockito.ArgumentCaptor;

import org.springframework.ai.chat.messages.AssistantMessage;
import org.springframework.ai.chat.messages.Message;
import org.springframework.ai.chat.messages.MessageType;
import org.springframework.ai.chat.metadata.ChatResponseMetadata;
import org.springframework.ai.chat.model.ChatModel;
import org.springframework.ai.chat.model.ChatResponse;
import org.springframework.ai.chat.model.Generation;
import org.springframework.ai.chat.prompt.ChatOptions;
import org.springframework.ai.chat.prompt.Prompt;
import org.springframework.boot.test.context.SpringBootTest;
import org.springframework.boot.test.context.SpringBootTest.WebEnvironment;
import org.springframework.boot.test.web.server.LocalServerPort;
import org.springframework.test.context.bean.override.mockito.MockitoBean;

import static org.assertj.core.api.Assertions.assertThat;
import static org.assertj.core.api.Assertions.tuple;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.BDDMockito.given;
import static org.mockito.BDDMockito.willThrow;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;

@SpringBootTest(webEnvironment = WebEnvironment.RANDOM_PORT, properties = "spring.ai.anthropic.api-key=test-key")
class ChatCompletionsTests {

	@LocalServerPort
	int port;

	@MockitoBean
	ChatModel chatModel;

	@BeforeEach
	void configureModelOptions() {
		given(chatModel.getOptions()).willReturn(ChatOptions.builder().build());
	}

	@Test
	void answersInWindows1252WithContentLength() throws IOException {
		ChatResponseMetadata metadata = ChatResponseMetadata.builder().id("msg_1").model("claude-test").build();
		given(chatModel.call(any(Prompt.class))).willReturn(new ChatResponse(
				List.of(new Generation(new AssistantMessage("Grüße für 5 € 😀\nTschüs"))), metadata));

		Wire.Reply reply = Wire.post(port, """
				{"model":"ignored","messages":[{"role":"user","content":"Grüße"},\
				{"role":"assistant","content":"Hallo"},{"role":"user","content":"Kostet 5 €?"}]}""");

		assertThat(reply.status()).isEqualTo(200);
		assertWire(reply);
		assertThat(reply.body()).isEqualTo("""
				{"id":"msg_1","object":"chat.completion","model":"claude-test","choices":[{"index":0,\
				"message":{"role":"assistant","content":"Grüße für 5 € ?\\nTschüs"},"finish_reason":"stop"}]}"""
			.getBytes(Wire.WINDOWS_1252));
		assertThat(HexFormat.of().formatHex(reply.body())).contains("66fc7220352080203f5c6e");

		ArgumentCaptor<Prompt> prompt = ArgumentCaptor.forClass(Prompt.class);
		verify(chatModel).call(prompt.capture());
		assertThat(prompt.getValue().getInstructions()).extracting(Message::getMessageType, Message::getText)
			.containsExactly(tuple(MessageType.SYSTEM, AiGatewayApplication.SYSTEM),
					tuple(MessageType.USER, "Grüße"), tuple(MessageType.ASSISTANT, "Hallo"),
					tuple(MessageType.USER, "Kostet 5 €?"));
	}

	@ParameterizedTest
	@ValueSource(strings = { "not json", "{}", "{\"messages\":[]}",
			"{\"messages\":[{\"role\":\"system\",\"content\":\"x\"}]}", "{\"messages\":[{\"role\":\"user\"}]}" })
	void rejectsMalformedRequest(String body) throws IOException {
		Wire.Reply reply = Wire.post(port, body);

		assertThat(reply.status()).isEqualTo(400);
		assertError(reply, "The gateway could not read the request.", "request");
		verifyNoInteractions(chatModel);
	}

	@Test
	void reportsProviderRefusal() throws IOException {
		willThrow(UnauthorizedException.builder().headers(Headers.builder().build()).body(JsonValue.from("denied")).build())
			.given(chatModel).call(any(Prompt.class));

		Wire.Reply reply = Wire.post(port, "{\"messages\":[{\"role\":\"user\",\"content\":\"hallo\"}]}");

		assertThat(reply.status()).isEqualTo(502);
		assertError(reply, "The AI provider refused the request.", "provider");
	}

	@Test
	void reportsUnreachableProvider() throws IOException {
		willThrow(new AnthropicIoException("Request failed")).given(chatModel).call(any(Prompt.class));

		Wire.Reply reply = Wire.post(port, "{\"messages\":[{\"role\":\"user\",\"content\":\"hallo\"}]}");

		assertThat(reply.status()).isEqualTo(504);
		assertError(reply, "The AI provider cannot be reached.", "network");
	}

	static void assertWire(Wire.Reply reply) {
		assertThat(reply.headers().getFirst("Content-Type")).isEqualTo("application/json;charset=windows-1252");
		assertThat(reply.headers().getFirst("Content-Length")).isEqualTo(String.valueOf(reply.body().length));
		assertThat(reply.headers().containsHeader("Transfer-Encoding")).isFalse();
	}

	static void assertError(Wire.Reply reply, String message, String type) {
		assertWire(reply);
		assertThat(new String(reply.body(), Wire.WINDOWS_1252))
			.isEqualTo("{\"error\":{\"message\":\"" + message + "\",\"type\":\"" + type + "\"}}");
	}

}
