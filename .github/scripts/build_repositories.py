"""Build signed stable APT and RPM repositories from verified FreeIDE Release assets.

The caller must download only nondraft stable Releases and verify SHA256SUMS
before invoking this script. RPM copies are signed before metadata is generated;
the original downloaded assets are never changed. Python 3.12+, dpkg-deb,
dpkg-scanpackages, apt-ftparchive, rpm, rpm2cpio, cpio, rpmsign, createrepo_c
and gpg are required.
"""

import argparse
import gzip
import hashlib
import os
from pathlib import Path, PurePosixPath
import re
import subprocess
import shutil
import tempfile
from urllib.parse import urlsplit


ASSET = re.compile(r"FreeIDE-(.+)-linux-(amd64\.deb|x86_64\.rpm)\Z")
SEMVER = re.compile(
    r"(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)"
    r"(?:-([0-9A-Za-z-]+(?:\.[0-9A-Za-z-]+)*))?"
    r"(?:\+([0-9A-Za-z-]+(?:\.[0-9A-Za-z-]+)*))?\Z"
)


def parse_version(version):
    match = SEMVER.fullmatch(version)
    if not match or any(part.isdigit() and len(part) > 1 and part[0] == "0"
                        for part in (match[4] or "").split(".")):
        raise RuntimeError(f"Invalid manifest SemVer: {version!r}")
    return ".".join(match.group(1, 2, 3)), match[4] or "", match[5] or ""


def package_versions(version):
    base, prerelease, metadata = parse_version(version)
    debian = base + ("~" + prerelease if prerelease else "") + ("+" + metadata if metadata else "")
    rpm = base + ("~" + prerelease.replace("-", "_") if prerelease else "")
    rpm += "+" + metadata.replace("-", "_") if metadata else ""
    return debian + "-1", rpm, "1"


def run(argv, **kwargs):
    return subprocess.run(argv, check=True, **kwargs)


def text(argv, **kwargs):
    return run(argv, stdout=subprocess.PIPE, text=True, **kwargs).stdout


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def check_payload_paths(names, source):
    has_binary = False
    has_resources = False
    for name in names:
        posix = PurePosixPath(name)
        if not posix.is_absolute() or ".." in posix.parts or "\n" in name or "\t" in name:
            raise RuntimeError(f"Unsafe payload path in {source}: {name!r}")
        if posix.name == "FreeIDE" and "bin" in posix.parts:
            has_binary = True
        if posix.name == "resources.bin":
            has_resources = True
    if not has_binary or not has_resources:
        raise RuntimeError(f"Package {source} is missing FreeIDE binary or resources.bin")


def validate_deb(path, version):
    fields = text(["dpkg-deb", "--field", str(path), "Package", "Architecture", "Version"])
    parsed = {}
    for line in fields.splitlines():
        if ":" in line:
            k, v = line.split(":", 1)
            parsed[k.strip()] = v.strip()
    expected_version, _, _ = package_versions(version)
    if parsed != {"Package": "freeide", "Architecture": "amd64", "Version": expected_version}:
        raise RuntimeError(f"Unexpected deb name, architecture, or version in {path}: {parsed!r}")
    listing = text(["dpkg-deb", "--contents", str(path)])
    names = []
    for line in listing.splitlines():
        parts = line.split()
        if not parts:
            continue
        raw_name = parts[-1]
        if raw_name == "->":
            continue
        if "->" in parts:
            idx = parts.index("->")
            raw_name = parts[idx - 1]
        rel = raw_name.lstrip(".")
        if not rel.startswith("/"):
            rel = "/" + rel
        names.append(rel.rstrip("/") or "/")
    check_payload_paths(names, path)


def validate_rpm(path, version):
    _, expected_version, expected_release = package_versions(version)
    identity = text(["rpm", "-qp", "--qf", "%{NAME}\t%{ARCH}\t%{VERSION}\t%{RELEASE}", str(path)]).strip().split("\t")
    if identity != ["freeide", "x86_64", expected_version, expected_release]:
        raise RuntimeError(f"Unexpected rpm name, architecture, or version in {path}: {identity!r}")
    listing = text(["rpm", "-qpl", str(path)])
    names = [line.strip() for line in listing.splitlines() if line.strip()]
    check_payload_paths(names, path)


def collect_assets(root):
    assets = []
    identities = {}
    filenames = {}
    for path in sorted(root.rglob("*")):
        if path.suffix.lower() not in {".deb", ".rpm"}:
            continue
        if path.is_symlink() or not path.is_file() or path.stat().st_size == 0:
            raise RuntimeError(f"Not a nonempty regular package: {path}")
        match = ASSET.fullmatch(path.name)
        if not match:
            raise RuntimeError(f"Unsafe or unexpected Release package filename: {path.name!r}")
        version = match[1]
        _, prerelease, _ = parse_version(version)
        if prerelease:
            raise RuntimeError(f"Prerelease cannot enter the stable repositories: {path.name}")
        kind = path.suffix[1:]
        versions = package_versions(version)
        identity = (kind, versions[0] if kind == "deb" else versions[1:])
        checksum = digest(path)
        previous = identities.get(identity)
        if previous is not None:
            if previous != (path.name, checksum):
                raise RuntimeError(f"Conflicting package identity: {path.name}")
            continue
        if path.name in filenames and filenames[path.name] != checksum:
            raise RuntimeError(f"Release asset changed content: {path.name}")
        (validate_deb if kind == "deb" else validate_rpm)(path, version)
        identities[identity] = (path.name, checksum)
        filenames[path.name] = checksum
        assets.append((path, kind))
    return assets


def gpg_sign(source, destination, fingerprint, clear=False):
    command = [
        "gpg", "--batch", "--yes", "--pinentry-mode", "loopback", "--passphrase-fd", "0",
        "--local-user", fingerprint, "--digest-algo", "SHA256", "--armor",
        "--output", str(destination), "--clearsign" if clear else "--detach-sign", str(source),
    ]
    run(command, input=os.environ.get("REPOSITORY_GPG_PASSPHRASE", "").encode() + b"\n")


def build_apt(root, fingerprint):
    pool = root / "pool/main/f/freeide"
    pool.mkdir(parents=True, exist_ok=True)
    binary = root / "dists/stable/main/binary-amd64"
    binary.mkdir(parents=True)
    packages = run(["dpkg-scanpackages", "--multiversion", "pool", "/dev/null"],
                   cwd=root, stdout=subprocess.PIPE).stdout
    (binary / "Packages").write_bytes(packages)
    (binary / "Packages.gz").write_bytes(gzip.compress(packages, mtime=0))
    suite = root / "dists/stable"
    release = run([
        "apt-ftparchive", "-o", "APT::FTPArchive::Release::Origin=FreeIDE",
        "-o", "APT::FTPArchive::Release::Label=FreeIDE",
        "-o", "APT::FTPArchive::Release::Suite=stable",
        "-o", "APT::FTPArchive::Release::Codename=stable",
        "-o", "APT::FTPArchive::Release::Architectures=amd64",
        "-o", "APT::FTPArchive::Release::Components=main",
        "-o", "APT::FTPArchive::Release::Description=FreeIDE stable packages",
        "release", ".",
    ], cwd=suite, stdout=subprocess.PIPE).stdout
    (suite / "Release").write_bytes(release)
    gpg_sign(suite / "Release", suite / "InRelease", fingerprint, clear=True)
    gpg_sign(suite / "Release", suite / "Release.gpg", fingerprint)


def build_rpm(root, fingerprint, public_key, base_url, work):
    architecture = root / "x86_64"
    architecture.mkdir(parents=True, exist_ok=True)
    passphrase = work / "passphrase"
    fd = os.open(passphrase, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
    with os.fdopen(fd, "w", encoding="utf-8") as stream:
        stream.write(os.environ.get("REPOSITORY_GPG_PASSPHRASE", "") + "\n")
    database = work / "rpmdb"
    database.mkdir()
    run(["rpm", "--dbpath", str(database), "--import", str(public_key)])
    for path in sorted(architecture.glob("*.rpm")):
        command = [
            "rpmsign", "--define", f"__gpg {shutil.which('gpg') or 'gpg'}",
            "--define", f"_gpg_name {fingerprint}",
            "--define", f"_openpgp_sign_id {fingerprint}",
            "--define", "_gpg_digest_algo sha256", "--define", "_openpgp_sign gpg",
            "--define", f"_gpg_sign_cmd_extra_args --batch --pinentry-mode loopback --passphrase-file {passphrase}",
        ]
        if os.environ.get("GNUPGHOME"):
            command += ["--define", f"_gpg_path {os.environ['GNUPGHOME']}"]
        run(command + ["--resign", str(path)])
        report = text(["rpm", "--dbpath", str(database), "--checksig", "--verbose", str(path)])
        if not re.search(r"(?im)^.*signature.*: OK\s*$", report):
            raise RuntimeError(f"RPM signature was not verified: {path.name}\n{report}")
    run(["createrepo_c", "--checksum", "sha256", "--general-compress-type", "gz", str(architecture)])
    metadata = architecture / "repodata/repomd.xml"
    gpg_sign(metadata, metadata.with_suffix(".xml.asc"), fingerprint)
    (root / "freeide.repo").write_text(
        "[freeide]\nname=FreeIDE stable\n"
        f"baseurl={base_url}/rpm/x86_64/\n"
        "enabled=1\ngpgcheck=1\nrepo_gpgcheck=1\n"
        f"gpgkey={base_url}/rpm/freeide.asc\n",
        encoding="utf-8",
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--input", type=Path, required=True, help="Recursively scanned, checksum-verified stable Release downloads")
    parser.add_argument("--output", type=Path, required=True, help="Site root; replaces only apt/ and rpm/ after successful generation")
    parser.add_argument("--base-url", required=True, help="Public HTTPS Pages site URL, including its project path")
    args = parser.parse_args()
    fingerprint = os.environ.get("REPOSITORY_GPG_FINGERPRINT", "").upper()
    if not re.fullmatch(r"[0-9A-F]{40}", fingerprint):
        raise RuntimeError("REPOSITORY_GPG_FINGERPRINT must identify the imported signing key by its full fingerprint")
    if "\n" in os.environ.get("REPOSITORY_GPG_PASSPHRASE", "") or "\r" in os.environ.get("REPOSITORY_GPG_PASSPHRASE", ""):
        raise RuntimeError("Repository signing passphrase must be a single line")
    base_url = args.base_url.rstrip("/")
    url = urlsplit(base_url)
    if (url.scheme != "https" or not url.netloc or url.username or url.password or url.query or url.fragment
            or any(character.isspace() for character in base_url) or "$" in base_url):
        raise RuntimeError("--base-url must be an HTTPS site URL without credentials, query, fragment or whitespace")
    source = args.input.resolve(strict=True)
    output = args.output.resolve()
    if not source.is_dir() or source == output or source.is_relative_to(output) or output.is_relative_to(source):
        raise RuntimeError("Input and site output must be separate, non-overlapping directories")
    assets = collect_assets(source)
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="freeide-repositories-", dir=output.parent) as temporary:
        work = Path(temporary)
        site = work / "site"
        apt = site / "apt"
        rpm = site / "rpm"
        (apt / "pool/main/f/freeide").mkdir(parents=True)
        (rpm / "x86_64").mkdir(parents=True)
        public_key = run(["gpg", "--batch", "--armor", "--export", fingerprint], stdout=subprocess.PIPE).stdout
        if not public_key:
            raise RuntimeError("Signing public key is not available in the GPG keyring")
        (apt / "freeide.asc").write_bytes(public_key)
        (rpm / "freeide.asc").write_bytes(public_key)
        for path, kind in assets:
            destination = apt / "pool/main/f/freeide" if kind == "deb" else rpm / "x86_64"
            shutil.copyfile(path, destination / path.name)
        build_apt(apt, fingerprint)
        build_rpm(rpm, fingerprint, rpm / "freeide.asc", base_url, work)
        output.mkdir(parents=True, exist_ok=True)
        for name in ("apt", "rpm"):
            destination = output / name
            if destination.is_symlink() or (destination.exists() and not destination.is_dir()):
                raise RuntimeError(f"Refusing to replace non-directory site entry: {destination}")
        for name in ("apt", "rpm"):
            destination = output / name
            if destination.exists():
                shutil.rmtree(destination)
            shutil.move(site / name, destination)
    print(f"Published {len(assets)} validated native packages under {output / 'apt'} and {output / 'rpm'}")


if __name__ == "__main__":
    main()
