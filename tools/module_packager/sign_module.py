import hashlib
import json
import sys
from pathlib import Path

from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec

ROOT = Path(__file__).resolve().parents[2]
KEY_DIR = ROOT / "tools" / "module_packager" / "keys"
PRIV_KEY_PATH = KEY_DIR / "module_signing_priv.pem"
PUB_HEADER_PATH = ROOT / "main" / "modules" / "module_pubkey.h"
OUT_DIR = ROOT / "ota_release"

def ensure_signing_keypair():
    KEY_DIR.mkdir(parents=True, exist_ok=True)
    if PRIV_KEY_PATH.exists():
        priv = serialization.load_pem_private_key(PRIV_KEY_PATH.read_bytes(), password=None)
    else:
        priv = ec.generate_private_key(ec.SECP256R1())
        PRIV_KEY_PATH.write_bytes(
            priv.private_bytes(
                serialization.Encoding.PEM,
                serialization.PrivateFormat.PKCS8,
                serialization.NoEncryption(),
            )
        )
        print(f"Generated ECDSA-P256 signing key at {PRIV_KEY_PATH}")

    pub_pem = priv.public_key().public_bytes(
        serialization.Encoding.PEM,
        serialization.PublicFormat.SubjectPublicKeyInfo,
    ).decode("ascii").strip()

    lines = [f'"{line}\\n"' for line in pub_pem.splitlines()]
    header = (
        "#ifndef MODULE_PUBKEY_H\n"
        "#define MODULE_PUBKEY_H\n\n"
        "static const char ENOSE_MODULE_PUBLIC_KEY_PEM[] =\n"
        + "\n".join(lines)
        + ";\n\n#endif /* MODULE_PUBKEY_H */\n"
    )
    PUB_HEADER_PATH.write_text(header, encoding="ascii")
    return priv

def sign_elf_package(module_id: str, name: str, version: str, min_app_version: str, elf_path_str: str):
    priv = ensure_signing_keypair()
    elf_path = Path(elf_path_str).resolve()
    elf_bytes = elf_path.read_bytes()

    sha256_hex = hashlib.sha256(elf_bytes).hexdigest()
    sig_der = priv.sign(elf_bytes, ec.ECDSA(hashes.SHA256())).hex()

    OUT_DIR.mkdir(parents=True, exist_ok=True)
    manifest_path = OUT_DIR / "modules.json"
    manifest = json.loads(manifest_path.read_text(encoding="utf-8")) if manifest_path.exists() else {"schema_version": 1, "modules": {}}
    manifest["modules"][module_id] = {
        "name": name,
        "version": version,
        "abi_version": 1,
        "min_app_version": min_app_version,
        "url": f"https://raw.githubusercontent.com/solairaj-r5/E_NOSE/refs/heads/main/modules/{module_id}.elf",
        "size": len(elf_bytes),
        "sha256": sha256_hex,
        "signature": sig_der,
    }
    manifest_path.write_text(json.dumps(manifest, indent=2), encoding="utf-8")
    print(f"Signed {elf_path.name} ({len(elf_bytes)} bytes, sha256={sha256_hex[:16]}...) -> {manifest_path}")

if __name__ == "__main__":
    if len(sys.argv) < 6:
        print("Usage: python sign_module.py <module_id> <display_name> <version> <min_app_version> <path_to_elf>")
        sys.exit(1)
    sign_elf_package(sys.argv[1], sys.argv[2], sys.argv[3], sys.argv[4], sys.argv[5])
