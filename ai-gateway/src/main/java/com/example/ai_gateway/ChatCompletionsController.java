package com.example.ai_gateway;

import java.nio.charset.Charset;
import java.util.List;
import java.util.Optional;

import com.anthropic.errors.AnthropicIoException;
import com.anthropic.errors.AnthropicServiceException;
import com.fasterxml.jackson.annotation.JsonProperty;
import org.apache.commons.logging.Log;
import org.apache.commons.logging.LogFactory;
import tools.jackson.databind.json.JsonMapper;

import org.springframework.ai.chat.client.ChatClient;
import org.springframework.ai.chat.messages.AssistantMessage;
import org.springframework.ai.chat.messages.Message;
import org.springframework.ai.chat.messages.UserMessage;
import org.springframework.ai.chat.model.ChatResponse;
import org.springframework.ai.model.anthropic.autoconfigure.AnthropicConnectionProperties;
import org.springframework.http.HttpStatus;
import org.springframework.http.MediaType;
import org.springframework.http.ResponseEntity;
import org.springframework.http.converter.HttpMessageNotReadableException;
import org.springframework.util.StringUtils;
import org.springframework.web.bind.annotation.ExceptionHandler;
import org.springframework.web.bind.annotation.PostMapping;
import org.springframework.web.bind.annotation.RequestBody;
import org.springframework.web.bind.annotation.RestController;

@RestController
class ChatCompletionsController {

	private static final Charset WINDOWS_1252 = Charset.forName("windows-1252");

	private static final MediaType JSON_WINDOWS_1252 = new MediaType(MediaType.APPLICATION_JSON, WINDOWS_1252);

	private static final Log logger = LogFactory.getLog(ChatCompletionsController.class);

	private final ChatClient chatClient;

	private final JsonMapper jsonMapper;


	ChatCompletionsController(ChatClient.Builder builder, JsonMapper jsonMapper) {
		this.chatClient = builder.build();
		this.jsonMapper = jsonMapper;
	}

	@PostMapping("/v1/chat/completions")
	ResponseEntity<byte[]> complete(@RequestBody ChatRequest request) {

		List<Message> conversation = request.messages().stream().map(ChatMessage::toMessage).toList();
		ChatResponse response = chatClient.prompt().messages(conversation).call().chatResponse();
		String content = Optional.ofNullable(response.getResult()).map(g -> g.getOutput().getText()).orElse("");
		ChatCompletion completion = new ChatCompletion(response.getMetadata().getId(), "chat.completion",
				response.getMetadata().getModel(),
				List.of(new Choice(0, new ChatMessage(Role.ASSISTANT, content), "stop")));
		return json(HttpStatus.OK, completion);
	}

	@ExceptionHandler
	ResponseEntity<byte[]> malformed(HttpMessageNotReadableException ex) {
		return error(HttpStatus.BAD_REQUEST, "request", "The gateway could not read the request.");
	}

	@ExceptionHandler
	ResponseEntity<byte[]> refused(AnthropicServiceException ex) {
		logger.warn("Provider refused the request: " + ex.getMessage());
		return error(HttpStatus.BAD_GATEWAY, "provider", "The AI provider refused the request.");
	}

	@ExceptionHandler
	ResponseEntity<byte[]> unreachable(AnthropicIoException ex) {
		logger.warn("Provider unreachable: " + ex.getMessage(), ex);
		return error(HttpStatus.GATEWAY_TIMEOUT, "network", "The AI provider cannot be reached.");
	}

	private ResponseEntity<byte[]> error(HttpStatus status, String type, String message) {
		return json(status, new ErrorReply(new ErrorDetail(message, type)));
	}

	private ResponseEntity<byte[]> json(HttpStatus status, Object body) {
		byte[] bytes = jsonMapper.writeValueAsString(body).getBytes(WINDOWS_1252);
		return ResponseEntity.status(status).contentType(JSON_WINDOWS_1252).body(bytes);
	}

	enum Role {

		@JsonProperty("user")
		USER,

		@JsonProperty("assistant")
		ASSISTANT

	}

	record ChatRequest(List<ChatMessage> messages) {

		ChatRequest {
			if (messages == null || messages.isEmpty()) {
				throw new IllegalArgumentException("messages must not be empty");
			}
		}

	}

	record ChatMessage(Role role, String content) {

		ChatMessage {
			if (role == null || content == null) {
				throw new IllegalArgumentException("role and content are required");
			}
		}

		Message toMessage() {
			return switch (role) {
				case USER -> new UserMessage(content);
				case ASSISTANT -> new AssistantMessage(content);
			};
		}

	}

	record ChatCompletion(String id, String object, String model, List<Choice> choices) {
	}

	record Choice(int index, ChatMessage message, @JsonProperty("finish_reason") String finishReason) {
	}

	record ErrorReply(ErrorDetail error) {
	}

	record ErrorDetail(String message, String type) {
	}

}
