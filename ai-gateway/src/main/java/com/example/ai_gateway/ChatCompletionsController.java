package com.example.ai_gateway;

import java.nio.charset.Charset;
import java.util.List;
import java.util.Objects;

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
import org.springframework.ai.chat.model.Generation;
import org.springframework.ai.retry.NonTransientAiException;
import org.springframework.ai.retry.TransientAiException;
import org.springframework.http.HttpStatus;
import org.springframework.http.MediaType;
import org.springframework.http.ResponseEntity;
import org.springframework.http.converter.HttpMessageNotReadableException;
import org.springframework.web.bind.annotation.ExceptionHandler;
import org.springframework.web.bind.annotation.PostMapping;
import org.springframework.web.bind.annotation.RequestBody;
import org.springframework.web.bind.annotation.RestController;
import org.springframework.web.client.ResourceAccessException;
import org.springframework.util.Assert;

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
		Generation result = response != null ? response.getResult() : null;
		String content = result != null ? result.getOutput().getText() : null;
		if (content == null || content.isBlank()) {
			return error(HttpStatus.BAD_GATEWAY, "provider", "The AI provider returned an empty reply.");
		}
		ChatCompletion completion = new ChatCompletion(response.getMetadata().getId(), "chat.completion",
				response.getMetadata().getModel(),
				List.of(new Choice(0, new ChatMessage(Role.ASSISTANT, content), "stop")));
		return json(HttpStatus.OK, completion);
	}

	@ExceptionHandler
	ResponseEntity<byte[]> malformed(HttpMessageNotReadableException ex) {
		return error(HttpStatus.BAD_REQUEST, "request", "The gateway could not read the request.");
	}

	@ExceptionHandler({ NonTransientAiException.class, TransientAiException.class, AnthropicServiceException.class })
	ResponseEntity<byte[]> refused(RuntimeException ex) {
		logger.warn("Provider refused the request: " + ex.getMessage());
		return error(HttpStatus.BAD_GATEWAY, "provider", "The AI provider refused the request.");
	}

	@ExceptionHandler({ ResourceAccessException.class, AnthropicIoException.class })
	ResponseEntity<byte[]> unreachable(RuntimeException ex) {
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
			Assert.notEmpty(messages, "messages must not be empty");
		}

	}

	record ChatMessage(Role role, String content) {

		ChatMessage {
			Assert.notNull(role, "role must not be null");
			Assert.notNull(content, "content must not be null");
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
