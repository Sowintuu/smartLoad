import http.server
import shutil
import ssl
import subprocess
import threading
import urllib.error
import urllib.request

import pytest

from smartload_ui import tls


@pytest.fixture
def cert(tmp_path):
    """Self-signed certificate for 127.0.0.1 (key, cert)."""
    if not shutil.which("openssl"):
        pytest.skip("openssl not found")
    key = tmp_path / "key.pem"
    crt = tmp_path / "cert.pem"
    subprocess.run(
        ["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes",
         "-keyout", str(key), "-out", str(crt), "-days", "1",
         "-subj", "/CN=127.0.0.1", "-addext", "subjectAltName=IP:127.0.0.1"],
        check=True, capture_output=True)
    return key, crt


@pytest.fixture
def https_server(cert):
    key, crt = cert

    class Handler(http.server.BaseHTTPRequestHandler):
        def do_GET(self):
            self.send_response(200)
            self.end_headers()
            self.wfile.write(b"ok")

        def log_message(self, *args):
            pass

    httpd = http.server.HTTPServer(("127.0.0.1", 0), Handler)
    server_context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    server_context.load_cert_chain(crt, key)
    httpd.socket = server_context.wrap_socket(httpd.socket, server_side=True)
    thread = threading.Thread(target=httpd.serve_forever, daemon=True)
    thread.start()
    yield f"https://127.0.0.1:{httpd.server_port}/", crt
    httpd.shutdown()


def no_system_certs(monkeypatch):
    monkeypatch.setattr(tls, "_has_system_certs", lambda context: False)


def get(url, context):
    with urllib.request.urlopen(url, timeout=5, context=context) as reply:
        return reply.read()


def test_system_store_used_when_present(monkeypatch, tmp_path):
    monkeypatch.setattr(tls, "_has_system_certs", lambda context: True)
    missing = tmp_path / "none.pem"
    context = tls.create_context(ca_files=(str(missing),), ca_dirs=())
    assert context.verify_mode == ssl.CERT_REQUIRED
    assert context.check_hostname


def test_fallback_ca_file(monkeypatch, https_server, tmp_path):
    url, crt = https_server
    no_system_certs(monkeypatch)
    # Without the CA the request fails as in the reported bug
    monkeypatch.setattr(tls, "certifi", None)
    empty = tls.create_context(ca_files=(), ca_dirs=())
    with pytest.raises(urllib.error.URLError, match="CERTIFICATE_VERIFY"):
        get(url, empty)
    # First existing bundle of the list is taken
    context = tls.create_context(
        ca_files=(str(tmp_path / "none.pem"), str(crt)), ca_dirs=())
    assert get(url, context) == b"ok"


def test_fallback_certifi(monkeypatch, https_server):
    url, crt = https_server
    no_system_certs(monkeypatch)
    context = tls.create_context(ca_files=(), ca_dirs=(),
                                 certifi_file=str(crt))
    assert get(url, context) == b"ok"


def test_default_context_is_shared():
    assert tls.default_context() is tls.default_context()
