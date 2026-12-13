// tools/nettest: the plugin's CoopHttpRequest (core/src/win.cpp, WinHTTP) for the unit tests: plain http on a socket, enough for the local
// crashd's /v1/signal (HTTP/1.0, the whole answer until the server closes).
#include <netdb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

bool
CoopHttpRequest(const char *method, const char *url, const char *body, int timeoutMs, int *status, char *answer, int answerSize)
{
	*status = 0;
	answer[0] = 0;
	char host[128], port[8] = "80";
	const char *rest = strncmp(url, "http://", 7) == 0 ? url + 7 : NULL;
	if(!rest) return false;
	const char *path = strchr(rest, '/');
	std::string hostPort(rest, path ? (size_t)(path - rest) : strlen(rest));
	size_t colon = hostPort.find(':');
	snprintf(host, sizeof(host), "%s", hostPort.substr(0, colon).c_str());
	if(colon != std::string::npos) snprintf(port, sizeof(port), "%s", hostPort.substr(colon + 1).c_str());
	addrinfo hints = {}, *res = NULL;
	hints.ai_family = AF_INET;
	hints.ai_socktype = SOCK_STREAM;
	if(getaddrinfo(host, port, &hints, &res) != 0 || !res) return false;
	int s = socket(AF_INET, SOCK_STREAM, 0);
	timeval tv = { timeoutMs / 1000, timeoutMs % 1000 * 1000 };
	setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
	bool connected = connect(s, res->ai_addr, res->ai_addrlen) == 0;
	freeaddrinfo(res);
	if(!connected){
		close(s);
		return false;
	}
	std::string req = std::string(method) + " " + (path ? path : "/") + " HTTP/1.0\r\nHost: " + hostPort + "\r\n";
	if(body) req += "Content-Type: text/plain\r\nContent-Length: " + std::to_string(strlen(body)) + "\r\n\r\n" + body;
	else req += "\r\n";
	if(send(s, req.data(), req.size(), 0) != (ssize_t)req.size()){
		close(s);
		return false;
	}
	std::string got;
	char buf[1024];
	ssize_t n;
	while((n = recv(s, buf, sizeof(buf), 0)) > 0) got.append(buf, n);
	close(s);
	size_t head = got.find("\r\n\r\n");
	if(head == std::string::npos || sscanf(got.c_str(), "HTTP/%*s %d", status) != 1) return false;
	snprintf(answer, answerSize, "%s", got.c_str() + head + 4);
	return true;
}
