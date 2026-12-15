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
		QUrl base_url; //API base URL ending in /v1, with an optional trailing slash.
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

	explicit LlmClient(const Config& config);

	//Blocks until the response or deadline. Requires a Qt application and should run off the GUI thread.
	Response query(const QString& prompt, const QString& system_prompt = {}) const;
	//Additional Chat Completions parameters. Model and messages are always set by this client.
	Response query(const QString& prompt, const QString& system_prompt, const QJsonObject& options) const;

private:
	Config config_;
	QUrl endpoint_;
};

#endif // LLMCLIENT_H
