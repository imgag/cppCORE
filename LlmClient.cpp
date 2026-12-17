#include "LlmClient.h"
#include "Exceptions.h"
#include "HttpRequestHandler.h"
#include <QEventLoop>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QThread>
#include <QThreadPool>
#include <QTimer>

namespace
{
	std::optional<qint64> tokenCount(const QJsonValue& value)
	{
		const qint64 count = value.toInteger(-1);
		if (count < 0) return std::nullopt;
		return count;
	}

	ServerReply postWithTimeout(const QString& url, const QByteArray& data, const HttpHeaders& headers, int timeout_ms)
	{
		//Keep the handler's blocking event loop on a private worker so a timeout only stops this request.
		ServerReply reply;
		bool timed_out = false;
		QEventLoop loop;
		QThreadPool pool;
		pool.start([&]()
		{
			try
			{
				HttpRequestHandler handler;
				QTimer::singleShot(timeout_ms, Qt::PreciseTimer, &handler, [&timed_out]()
				{
					timed_out = true;
					QThread::currentThread()->quit();
				});
				reply = handler.post(url, data, headers);
			}
			catch (const HttpException& error)
			{
				//Only pass the status back. The response and error message may contain the prompt.
				reply.status_code = error.status_code();
			}
			catch (...)
			{
				reply.status_code = 0;
			}
			QMetaObject::invokeMethod(&loop, &QEventLoop::quit, Qt::QueuedConnection);
		});
		loop.exec();
		pool.waitForDone();

		if (timed_out) THROW(NetworkException, "LLM request timed out");
		return reply;
	}
}

LlmClient::LlmClient(const Config& config)
	: config_(config)
	, endpoint_(config.base_url)
{
	const QString scheme = endpoint_.scheme();
	if (!endpoint_.isValid() || (scheme != "https" && scheme != "http") || endpoint_.host().isEmpty()
		|| !endpoint_.userInfo().isEmpty() || endpoint_.hasQuery() || endpoint_.hasFragment())
	{
		THROW(ArgumentException, "Invalid LLM API base URL");
	}
	if (config_.model.trimmed().isEmpty()) THROW(ArgumentException, "LLM model is required");
	if (config_.timeout_ms <= 0) THROW(ArgumentException, "LLM request timeout must be positive");

	QString path = endpoint_.path(QUrl::FullyEncoded);
	while (path.endsWith('/')) path.chop(1);
	if (!path.endsWith("/v1")) THROW(ArgumentException, "LLM API base URL must end in /v1");
	endpoint_.setPath(path + "/chat/completions", QUrl::StrictMode);
}

LlmClient::Response LlmClient::query(const QString& prompt, const QString& system_prompt) const
{
	return query(prompt, system_prompt, {});
}

LlmClient::Response LlmClient::query(const QString& prompt, const QString& system_prompt, const QJsonObject& options) const
{
	QJsonArray messages;
	if (!system_prompt.isEmpty()) messages.append(QJsonObject{{"role", "system"}, {"content", system_prompt}});
	messages.append(QJsonObject{{"role", "user"}, {"content", prompt}});
	QJsonObject payload = options;
	payload.insert("model", config_.model);
	payload.insert("messages", messages);

	HttpHeaders headers;
	for (auto it = config_.extra_headers.cbegin(); it != config_.extra_headers.cend(); ++it)
	{
		headers.insert(it.key().toLower(), it.value());
	}
	headers.insert("Content-Type", "application/json");
	if (!config_.api_key.isEmpty()) headers.insert("authorization", "Bearer " + config_.api_key);

	const QByteArray data = QJsonDocument(payload).toJson(QJsonDocument::Compact);
	const ServerReply reply = postWithTimeout(endpoint_.toString(), data, headers, config_.timeout_ms);
	const int status = reply.status_code;
	if (status == 0) THROW(NetworkException, "LLM request failed with a network error");
	if (status < 200 || status >= 300) THROW_HTTP(HttpException, "LLM request failed with HTTP status " + QString::number(status), status, {}, {});

	const QJsonObject result = QJsonDocument::fromJson(reply.body).object();
	const QJsonArray choices = result.value("choices").toArray();
	const QJsonObject choice = choices.isEmpty() ? QJsonObject{} : choices.first().toObject();
	const QJsonObject message = choice.value("message").toObject();
	const QJsonValue text = message.value("content");
	const QString finish_reason = choice.value("finish_reason").toString();
	if (!text.isString() || finish_reason.isEmpty())
	{
		if (message.value("refusal").isString()) THROW(FileParseException, "LLM refused the request");
		THROW(FileParseException, "LLM response does not contain a text completion and finish reason");
	}

	const QJsonObject usage = result.value("usage").toObject();
	return {text.toString(), finish_reason, tokenCount(usage.value("prompt_tokens")),
		tokenCount(usage.value("completion_tokens")), tokenCount(usage.value("total_tokens"))};
}
