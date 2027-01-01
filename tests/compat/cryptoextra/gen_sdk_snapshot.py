#!/usr/bin/env python3
"""Extract CommonCrypto constants and struct sizes from the macOS SDK headers.

Usage:
  gen_sdk_snapshot.py <repo-root> <out-json>        # generate snapshot
  gen_sdk_snapshot.py --check <repo-root> <json>    # verify json matches SDK
"""
import json
import os
import re
import subprocess
import sys

SDK_REL = "upstream/darling/Developer/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"


def strip_comments(text):
    text = re.sub(r"/\*.*?\*/", " ", text, flags=re.S)
    return re.sub(r"//[^\n]*", "", text)


def eval_int_expr(expr):
    expr = expr.strip()
    expr = re.sub(r"\b(0x[0-9a-fA-F]+|\d+)[uUlL]*\b", r"\1", expr)
    if not re.fullmatch(r"[0-9xXa-fA-F\s()+\-*|~]+", expr):
        raise ValueError(f"unexpected constant expression: {expr!r}")
    return int(eval(expr, {"__builtins__": {}}, {}))


def parse_header(path):
    raw = open(path, encoding="utf-8").read()
    src = strip_comments(raw)
    values = {}
    # enum blocks (anonymous or named)
    for m in re.finditer(r"\benum\b[^{]*\{(.*?)\}", src, re.S):
        cur = 0
        for part in m.group(1).split(","):
            part = part.strip()
            if not part:
                continue
            if "=" in part:
                name, expr = part.split("=", 1)
                name = name.strip()
                val = eval_int_expr(expr)
                values[name] = val
                cur = val + 1
            else:
                name = part.strip()
                values[name] = cur
                cur += 1
    # integer object-like #defines
    for line in raw.splitlines():
        m = re.match(r"\s*#define\s+([A-Za-z_]\w*)\s+([^/\s]+)", line)
        if m:
            name, expr = m.group(1), m.group(2).strip()
            expr_clean = expr.rstrip("uUlL")
            if re.fullmatch(r"(0x[0-9a-fA-F]+|\d+)", expr_clean):
                values.setdefault(name, int(expr_clean, 0))
    return values


def verify_darwin_struct_sizes(repo_root):
    sdkroot = os.path.join(repo_root, SDK_REL)
    if not os.path.isdir(sdkroot):
        return {}
    csrc = (
        "#include <CommonCrypto/CommonDigest.h>\n"
        "#include <CommonCrypto/CommonHMAC.h>\n"
        "#include <CommonCrypto/CommonKeyDerivation.h>\n"
        "#include <CommonCrypto/CommonCryptor.h>\n"
        "#include <CommonCrypto/CommonCryptoError.h>\n"
    )
    dump = subprocess.run(
        ["clang", "-target", "x86_64-apple-macos10.15", "-isysroot", sdkroot,
         "-Xclang", "-fdump-record-layouts-complete", "-fsyntax-only", "-x", "c", "-"],
        input=csrc.encode(), capture_output=True)
    if dump.returncode != 0:
        raise RuntimeError("clang record layout dump failed: " + dump.stderr.decode(errors="replace")[:800])
    text = dump.stdout.decode(errors="replace")
    tag_to_name = {
        "CC_MD4state_st": "CC_MD4_CTX",
        "CC_MD5state_st": "CC_MD5_CTX",
        "CC_SHA1state_st": "CC_SHA1_CTX",
        "CC_SHA256state_st": "CC_SHA256_CTX",
        "CC_SHA512state_st": "CC_SHA512_CTX",
    }
    sizes = {}
    for m in re.finditer(r"\| struct (CC_\w+)\n(.*?)\[sizeof=(\d+),", text, re.S):
        tag, sz = m.group(1), int(m.group(3))
        if tag in tag_to_name:
            sizes[tag_to_name[tag]] = sz
    csrc2 = csrc + (
        f"_Static_assert(sizeof(CCHmacContext) == 384, \"CCHmacContext\");\n"
        + "".join(f"_Static_assert(sizeof({n}) == {sz}, \"{n}\");\n" for n, sz in sizes.items())
        + "_Static_assert(sizeof(CC_LONG) == 4 && sizeof(CCOperation) == 4 && sizeof(CCAlgorithm) == 4 "
          "&& sizeof(CCOptions) == 4 && sizeof(CCCryptorStatus) == 4 && sizeof(CCHmacAlgorithm) == 4 "
          "&& sizeof(CCPBKDFAlgorithm) == 4 && sizeof(CCPseudoRandomAlgorithm) == 4, \"typedef sizes\");\n"
    )
    p = subprocess.run(
        ["clang", "-target", "x86_64-apple-macos10.15", "-isysroot", sdkroot,
         "-fsyntax-only", "-x", "c", "-"],
        input=csrc2.encode(), capture_output=True)
    if p.returncode != 0:
        raise RuntimeError("SDK static_assert failed: " + p.stderr.decode(errors="replace")[:800])
    sizes["CCHmacContext"] = 384
    return sizes


def extract(repo_root):
    inc = os.path.join(repo_root, SDK_REL, "usr", "include")
    files = {
        "error": os.path.join(inc, "CommonCrypto", "CommonCryptoError.h"),
        "cryptor": os.path.join(inc, "CommonCrypto", "CommonCryptor.h"),
        "digest": os.path.join(inc, "CommonCrypto", "CommonDigest.h"),
        "hmac": os.path.join(inc, "CommonCrypto", "CommonHMAC.h"),
        "kdf": os.path.join(inc, "CommonCrypto", "CommonKeyDerivation.h"),
    }
    allv = {}
    for p in files.values():
        allv.update(parse_header(p))
    wanted = [
        # errors
        "kCCSuccess", "kCCParamError", "kCCBufferTooSmall", "kCCMemoryFailure",
        "kCCAlignmentError", "kCCDecodeError", "kCCUnimplemented", "kCCOverflow",
        "kCCCallSequenceError", "kCCKeySizeError",
        # ops, algorithms, options
        "kCCEncrypt", "kCCDecrypt", "kCCAlgorithmAES", "kCCAlgorithmAES128",
        "kCCAlgorithmDES", "kCCAlgorithm3DES", "kCCAlgorithmRC4",
        "kCCOptionPKCS7Padding", "kCCOptionECBMode",
        "kCCKeySizeAES128", "kCCKeySizeAES192", "kCCKeySizeAES256", "kCCBlockSizeAES128",
        # digests
        "CC_MD4_DIGEST_LENGTH", "CC_MD5_DIGEST_LENGTH", "CC_SHA1_DIGEST_LENGTH",
        "CC_SHA224_DIGEST_LENGTH", "CC_SHA256_DIGEST_LENGTH",
        "CC_SHA384_DIGEST_LENGTH", "CC_SHA512_DIGEST_LENGTH",
        # hmac
        "kCCHmacAlgSHA1", "kCCHmacAlgMD5", "kCCHmacAlgSHA256", "kCCHmacAlgSHA384",
        "kCCHmacAlgSHA512", "kCCHmacAlgSHA224", "CC_HMAC_CONTEXT_SIZE",
        # pbkdf
        "kCCPBKDF2", "kCCPRFHmacAlgSHA1", "kCCPRFHmacAlgSHA224", "kCCPRFHmacAlgSHA256",
        "kCCPRFHmacAlgSHA384", "kCCPRFHmacAlgSHA512",
    ]
    constants = {k: allv[k] for k in wanted}
    sizes = verify_darwin_struct_sizes(repo_root)
    if not sizes:
        sizes = {"CC_MD4_CTX": 92, "CC_MD5_CTX": 92, "CC_SHA1_CTX": 96, "CC_SHA256_CTX": 104,
                 "CC_SHA512_CTX": 208, "CCHmacContext": 384}
    return {"constants": constants, "sizeof": sizes}


def main():
    args = sys.argv[1:]
    check = False
    if args and args[0] == "--check":
        check = True
        args = args[1:]
    repo_root, path = args[0], args[1]
    fresh = extract(repo_root)
    if check:
        old = json.load(open(path, encoding="utf-8"))
        if old != fresh:
            print("snapshot mismatch with SDK", file=sys.stderr)
            for k in fresh["constants"]:
                if old["constants"].get(k) != fresh["constants"][k]:
                    print(k, old["constants"].get(k), fresh["constants"][k], file=sys.stderr)
            return 1
        print("sdk snapshot matches live SDK headers and Darwin ABI sizes")
        return 0
    with open(path, "w", encoding="utf-8") as f:
        json.dump(fresh, f, indent=2, sort_keys=True)
        f.write("\n")
    print(f"wrote {path}: {len(fresh['constants'])} constants")
    return 0


if __name__ == "__main__":
    sys.exit(main())
