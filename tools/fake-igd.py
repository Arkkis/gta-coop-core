#!/usr/bin/env python3
"""fake-igd.py <ssdp port> <http port>: a pretend UPnP internet gateway on 127.0.0.1, for shared/coopupnp.cpp with COOP_SSDP=127.0.0.1:<ssdp port>.

Answers an M-SEARCH with the description's address, serves a description with one WANIPConnection:1 service (control path /ctl),
takes AddPortMapping / DeletePortMapping and answers GetExternalIPAddress with 203.0.113.5. Prints one line per request
(`ssdp search`, `get /desc.xml`, `soap AddPortMapping UDP 27015 -> 127.0.0.1:27015`, ...) and keeps the mappings it holds.
Used by tools/nettest (the UPnP test) and the host_online scenario. Runs until killed.
"""
import re, socket, sys, threading
from http.server import BaseHTTPRequestHandler, HTTPServer

ssdp_port, http_port = int(sys.argv[1]), int(sys.argv[2])
SVC = "urn:schemas-upnp-org:service:WANIPConnection:1"
mappings = {}	# (protocol, external port) -> internal client
lock = threading.Lock()

def say(line):
	print(line, flush=True)

def ssdp():
	s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
	s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
	s.bind(("127.0.0.1", ssdp_port))
	while True:
		data, peer = s.recvfrom(2048)
		if not data.startswith(b"M-SEARCH"): continue
		say("ssdp search")
		s.sendto(("HTTP/1.1 200 OK\r\nCACHE-CONTROL: max-age=120\r\nST: urn:schemas-upnp-org:device:InternetGatewayDevice:1\r\n"
			f"USN: uuid:fake-igd::urn:schemas-upnp-org:device:InternetGatewayDevice:1\r\nLocation: http://127.0.0.1:{http_port}/desc.xml\r\n\r\n").encode(), peer)

def tag(body, name):
	m = re.search(rf"<{name}>(.*?)</{name}>", body, re.S)
	return m.group(1) if m else ""

class Igd(BaseHTTPRequestHandler):
	protocol_version = "HTTP/1.0"	# one request a connection, closed after the answer
	def log_message(self, *a): pass
	def reply(self, code, body):
		b = body.encode()
		self.send_response(code)
		self.send_header("Content-Type", "text/xml; charset=\"utf-8\"")
		self.send_header("Content-Length", str(len(b)))
		self.end_headers()
		self.wfile.write(b)
	def do_GET(self):
		say("get " + self.path)
		if self.path != "/desc.xml": return self.reply(404, "")
		self.reply(200, '<?xml version="1.0"?><root xmlns="urn:schemas-upnp-org:device-1-0"><device><deviceType>urn:schemas-upnp-org:device:InternetGatewayDevice:1</deviceType>'
			f"<serviceList><service><serviceType>{SVC}</serviceType><serviceId>urn:upnp-org:serviceId:WANIPConn1</serviceId><controlURL>/ctl</controlURL></service></serviceList></device></root>")
	def do_POST(self):
		body = self.rfile.read(int(self.headers.get("Content-Length", 0))).decode(errors="replace")
		action = (self.headers.get("SOAPAction", "").strip('"').split("#") + [""])[1]
		if self.path != "/ctl": return self.reply(404, "")
		out = ""
		with lock:
			if action == "AddPortMapping":
				key = (tag(body, "NewProtocol"), tag(body, "NewExternalPort"))
				mappings[key] = tag(body, "NewInternalClient") + ":" + tag(body, "NewInternalPort")
				say(f"soap AddPortMapping {key[0]} {key[1]} -> {mappings[key]} lease {tag(body, 'NewLeaseDuration')}")
			elif action == "DeletePortMapping":
				key = (tag(body, "NewProtocol"), tag(body, "NewExternalPort"))
				say(f"soap DeletePortMapping {key[0]} {key[1]} " + ("removed" if mappings.pop(key, None) else "not mapped"))
			elif action == "GetExternalIPAddress":
				say("soap GetExternalIPAddress")
				out = "<NewExternalIPAddress>203.0.113.5</NewExternalIPAddress>"
			else:
				say("soap " + action + " refused")
				return self.reply(500, "<errorCode>401</errorCode>")
		self.reply(200, f'<?xml version="1.0"?><s:Envelope xmlns:s="http://schemas.xmlsoap.org/soap/envelope/"><s:Body><u:{action}Response xmlns:u="{SVC}">{out}</u:{action}Response></s:Body></s:Envelope>')

threading.Thread(target=ssdp, daemon=True).start()
HTTPServer(("127.0.0.1", http_port), Igd).serve_forever()
