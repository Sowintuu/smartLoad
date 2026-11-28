"""TLS context for HTTPS requests (SimBrief, docs/SPEC.md section 12.3).

The PyInstaller build carries the OpenSSL of the build machine, whose
built-in certificate paths (e.g. Ubuntu's /usr/lib/ssl) often do not exist
on the user's system (Fedora, Arch, openSUSE, ...). Then no root
certificate is loaded and every HTTPS request fails with
CERTIFICATE_VERIFY_FAILED. The system store stays first choice (it holds
locally added CAs); only if it is empty, the usual CA bundle locations and
finally the certifi bundle shipped in the build are tried.
"""

import functools
import os
import ssl

try:
    import certifi
except ImportError:      # not a runtime dependency; only in the build
    certifi = None

# CA bundles of the common distributions (same list as Go's crypto/x509)
CA_FILES = (
    "/etc/ssl/certs/ca-certificates.crt",                # Debian, Arch
    "/etc/pki/tls/certs/ca-bundle.crt",                  # Fedora, RHEL
    "/etc/ssl/ca-bundle.pem",                            # openSUSE
    "/etc/pki/tls/cacert.pem",                           # OpenELEC
    "/etc/pki/ca-trust/extracted/pem/tls-ca-bundle.pem",  # CentOS
    "/etc/ssl/cert.pem",                                 # Alpine, macOS
)
CA_DIRS = (
    "/etc/ssl/certs",
    "/etc/pki/tls/certs",
)


def _has_system_certs(context):
    if context.cert_store_stats().get("x509_ca", 0):
        return True
    # Certificates from a directory are only loaded on use, so they do
    # not show in the stats; an existing default directory counts.
    paths = ssl.get_default_verify_paths()
    return bool(paths.cafile or paths.capath)


def _certifi_file():
    if certifi is None:
        return None
    try:
        return certifi.where()
    except OSError:
        return None


def create_context(ca_files=CA_FILES, ca_dirs=CA_DIRS, certifi_file=None):
    """Default context; with a fallback when no system CAs were found."""
    context = ssl.create_default_context()
    if _has_system_certs(context):
        return context
    for path in ca_files:
        if os.path.isfile(path):
            try:
                context.load_verify_locations(cafile=path)
                return context
            except ssl.SSLError:
                continue
    # A directory may lack the hash links OpenSSL needs, so certifi is
    # added as well.
    for path in ca_dirs:
        if os.path.isdir(path):
            context.load_verify_locations(capath=path)
            break
    path = certifi_file or _certifi_file()
    if path and os.path.isfile(path):
        context.load_verify_locations(cafile=path)
    return context


@functools.lru_cache(maxsize=1)
def default_context():
    """Shared context for all HTTPS requests of the UI."""
    return create_context()
