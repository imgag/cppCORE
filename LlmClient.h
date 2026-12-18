#ifndef LLMCLIENT_H
#define LLMCLIENT_H

#include "cppCORE_global.h"
#include <QByteArray>
#include <QMap>
#include <QJsonObject>
#include <QString>
#include <QUrl>
#include <optional>

//Text chat client for servers implementing OpenAI Chat Completions.
class CPPCORESHARED_EXPORT LlmClient
{
public:
	struct Config
	{
		QUrl base_url; //protocol, host and port, e.g. 'https://api.openai.com:443/'. Append /v1/models, /v1/chat/completions or /v1/responses when calling.
		QString model;
		QByteArray api_key;
		QMap<QByteArray, QByteArray> extra_headers;
		int timeout_ms = 60000;
	};

	struct Response
	{
		QString text;
		QString finish_reason;
		std::optional<qint64> prompt_tokens;
		std::optional<qint64> completion_tokens;
		std::optional<qint64> total_tokens;
	};

	LlmClient(const Config& config, QString path = "/v1/chat/completions");

	//Blocks until the response or deadline. Requires a Qt application and should run off the GUI thread.
	Response query(const QString& prompt, const QString& system_prompt = {}) const;
	//Additional Chat Completions parameters. Model and messages are always set by this client.
	Response query(const QString& prompt, const QString& system_prompt, const QJsonObject& options) const;

private:
	Config config_;
	QUrl endpoint_;
};

#endif // LLMCLIENT_H
