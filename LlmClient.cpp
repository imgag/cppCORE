#include "LlmClient.h"
#include "Exceptions.h"
#include <QEventLoop>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QTimer>

namespace
{
	std::optional<qint64> tokenCount(const QJsonValue& value)
	{
		const qint64 count = value.toInteger(-1);
		if (count < 0) return std::nullopt;
		return count;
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

	QNetworkRequest request(endpoint_);
	request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
	for (auto it = config_.extra_headers.cbegin(); it != config_.extra_headers.cend(); ++it)
	{
		request.setRawHeader(it.key(), it.value());
	}
	request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
	if (!config_.api_key.isEmpty()) request.setRawHeader("Authorization", "Bearer " + config_.api_key);

	QNetworkAccessManager manager;
	QNetworkReply* reply = manager.post(request, QJsonDocument(payload).toJson(QJsonDocument::Compact));
	QEventLoop loop;
	QTimer deadline;
	bool timed_out = false;
	deadline.setSingleShot(true);
	QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
	QObject::connect(&deadline, &QTimer::timeout, &loop, [&]()
	{
		timed_out = true;
		reply->abort();
		loop.quit();
	});
	if (!reply->isFinished())
	{
		deadline.start(config_.timeout_ms);
		loop.exec();
	}
	if (timed_out) THROW(NetworkException, "LLM request timed out");

	const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
	if (status != 0 && (status < 200 || status >= 300))
	{
		THROW_HTTP(HttpException, "LLM request failed with HTTP status " + QString::number(status), status, {}, {});
	}
	if (reply->error() != QNetworkReply::NoError)
	{
		THROW(NetworkException, "LLM request failed with network error " + QString::number(reply->error()));
	}

	const QJsonObject result = QJsonDocument::fromJson(reply->readAll()).object();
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
