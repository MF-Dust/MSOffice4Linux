# 横向攻关 O：CommonCrypto（libSystem.B.dylib）+ Accelerate 剩余符号评估 + libresolv.9.dylib 离线子集

日期：2027-01-01（本机环境时间）。范围依据 `logs/prompts/O.md` 与 `docs/WORD-EXECUTION-PLAN.md` 第 9 节及“复用决策规则”。

## 0. 交付摘要与硬边界遵守

- 仓库只新增/修改了以下独占路径（其余仓库文件一律只读；未执行 `git add/commit/checkout/reset/clean`；未触碰 `build/compat/macho-run`、`compat/Makefile`、根 `compat/bindings.cpp`、根 `.tbd` 或 `compat/vimage*.c`）：
  - `compat/crypto_extra.h`、`compat/crypto_extra.cpp`（新增）
  - `tests/compat/cryptoextra/**`（新增：`run.sh`、`include/CommonCrypto.h`、`bindings.txt`、`libSystemCrypto.tbd`、`AccelerateExtra.tbd`、`libresolv.tbd`、`sdk_constants_snapshot.json`、`gen_sdk_snapshot.py`、`gen_expected.py`、`guest_crypto.c`）
  - `reports/horizontal/crypto-accel-notes.md`（本报告）
- 私有验证在 `bash logs/prepare-agent2.sh O` 生成的 `logs/agent-O/compat-src` 副本中修改 `Makefile` 与 `bindings.cpp` 完成；私有 runner 分别输出到独立 `OUT`（`logs/agent-O/out-gcc`、`logs/agent-O/out-clang`），`make -j2`。未扫描/运行任何真实 Office 二进制或 `dprefix-*`，未运行 Darling，未联网下载/安装包，未做任何真实 DNS 查询（`res_9_search` 保持未绑定并用负例证明）。
- 结果（真实执行）：
  - **GCC 私有 runner**：`SUMMARY cryptoextra passed=28 failed=0`（28/28 PASS，退出码 0）。
  - **Clang 私有 runner**：`SUMMARY cryptoextra passed=28 failed=0`（28/28 PASS，退出码 0，PASS 集合与 GCC 完全一致）。
  - **无 `upstream/`、无 `logs/` 干净检出模拟**：把 `cryptoextra`、`libSystem.tbd`、`Accelerate.tbd`、`compat/crypto_extra.*` 和仓库 `bindings.cpp` 拷入隔离临时目录运行 `run.sh`，28/28 通过并输出 `D5_SKIPPED Word.json not present`（常量使用已核验快照 `sdk_constants_snapshot.json`）。
  - **零警告、零 deprecation 豁免**：`compat/crypto_extra.cpp` 在 GCC 与 Clang 下以 `-Wall -Wextra -Werror -fexceptions`（无 `-Wno-deprecated-declarations`）直接编译通过；Makefile 默认规则编译日志中 `crypto_extra.cpp` 也无警告。
  - **宿主 ASan + LSan + UBSan 压力测试**：8 线程并发执行随机长度 AES 流式小缓冲重试、摘要/HMAC/PBKDF2、句柄误用，外加 8 线程并发 `CCCryptorRelease` 同一野句柄仅 1 个成功测试，GCC 与 Clang 两套 sanitizer 构建均输出 `ASAN_HOST_STRESS_OK`、无泄漏/UB/数据竞争相关内存错误报告。
  - **`--exports` 核对**：GCC 私有 runner `--exports` 共 1098 行，42 个新绑定 `(library, symbol)` 全部存在；按整行 `sort | uniq -d` 为 0，按第二列 Mach-O 符号名全局 `sort | uniq -d` 也为 0（Clang 私有 runner 同样为 0）。

---

## 1. SDK 常量与类型核对表（精确值 + 头文件行号）

以下路径前缀统一记作 `SDK/usr/include/`（本机 `SDK` = `upstream/darling/Developer/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk`）。全部数值由 `gen_sdk_snapshot.py` 从 SDK 头文件解析并生成 `sdk_constants_snapshot.json`；结构大小由 `clang -target x86_64-apple-macos10.15 -isysroot $SDK -Xclang -fdump-record-layouts-complete` 实测并经 `_Static_assert` 编译验证，非凭记忆填写。`run.sh` 在每次运行时会校验头文件常量 == 快照值、来宾 `sizeof` 静态断言 == 快照值；若 `upstream/` 存在还会现场重解析 SDK 比对快照完全一致（含宿主 `legacy` provider 无关的纯头文件检查）。

| 常量 / 类型 | 精确值 / 类型 | SDK 头文件与行号 |
|---|---|---|
| `kCCSuccess` | `0` | `CommonCrypto/CommonCryptoError.h:57` |
| `kCCParamError` | `-4300` | `CommonCrypto/CommonCryptoError.h:58` |
| `kCCBufferTooSmall` | `-4301` | `CommonCrypto/CommonCryptoError.h:59` |
| `kCCMemoryFailure` | `-4302` | `CommonCrypto/CommonCryptoError.h:60` |
| `kCCAlignmentError` | `-4303` | `CommonCrypto/CommonCryptoError.h:61` |
| `kCCDecodeError` | `-4304` | `CommonCrypto/CommonCryptoError.h:62` |
| `kCCUnimplemented` | `-4305` | `CommonCrypto/CommonCryptoError.h:63` |
| `kCCOverflow` / `kCCCallSequenceError` / `kCCKeySizeError` | `-4306` / `-4309` / `-4310` | `CommonCrypto/CommonCryptoError.h:64,67,68` |
| `CCStatus` / `CCCryptorStatus` | `int32_t` | `CommonCrypto/CommonCryptoError.h:71-72` |
| `CCCryptorRef` | `struct _CCCryptor *`（不透明指针） | `CommonCrypto/CommonCryptor.h:104` |
| `kCCEncrypt` / `kCCDecrypt` | `0` / `1` | `CommonCrypto/CommonCryptor.h:115-116` |
| `CCOperation` / `CCAlgorithm` / `CCOptions` | 均 `uint32_t` | `CommonCrypto/CommonCryptor.h:118,141,157` |
| `kCCAlgorithmAES128` / `kCCAlgorithmAES` | `0`（同值） | `CommonCrypto/CommonCryptor.h:132-133` |
| `kCCAlgorithmDES` / `3DES` / `CAST` / `RC4` / `RC2` / `Blowfish` | `1` / `2` / `3` / `4` / `5` / `6`（均**不支持**，返回 `kCCParamError`） | `CommonCrypto/CommonCryptor.h:134-139` |
| `kCCOptionPKCS7Padding` / `kCCOptionECBMode` | `0x0001` / `0x0002` | `CommonCrypto/CommonCryptor.h:153-154` |
| `kCCKeySizeAES128` / `AES192` / `AES256` | `16` / `24` / `32` | `CommonCrypto/CommonCryptor.h:181-183` |
| `kCCBlockSizeAES128` | `16` | `CommonCrypto/CommonCryptor.h:209` |
| `CC_LONG` / `CC_LONG64` | `uint32_t` / `uint64_t`（摘要一次性长度参数是 `CC_LONG` 即 `uint32_t`，不是 `size_t`） | `CommonCrypto/CommonDigest.h:63-64` |
| `CC_MD4_DIGEST_LENGTH` / `CC_MD5_DIGEST_LENGTH` | `16` / `16` | `CommonCrypto/CommonDigest.h:94,121` |
| `CC_SHA1_DIGEST_LENGTH` / `CC_SHA224_DIGEST_LENGTH` | `20` / `28` | `CommonCrypto/CommonDigest.h:147,168` |
| `CC_SHA256_DIGEST_LENGTH` / `CC_SHA384_DIGEST_LENGTH` / `CC_SHA512_DIGEST_LENGTH` | `32` / `48` / `64` | `CommonCrypto/CommonDigest.h:193,211,236` |
| 摘要上下文 `sizeof`（Darwin x86_64 ABI） | `CC_MD4_CTX`=92、`CC_MD5_CTX`=92、`CC_SHA1_CTX`=**96**、`CC_SHA256_CTX`=104、`CC_SHA512_CTX`=208 | `CommonCrypto/CommonDigest.h`（实测 clang record layout + `_Static_assert`；SHA1 是 96 不是 92，已用编译期断言核实） |
| `CCHmacAlgorithm` | `uint32_t` | `CommonCrypto/CommonHMAC.h:58` |
| `kCCHmacAlgSHA1` / `MD5` / `SHA256` / `SHA384` / `SHA512` / `SHA224` | `0` / `1` / `2` / `3` / `4` / `5`（枚举自增，顺序非直觉，必须按表映射） | `CommonCrypto/CommonHMAC.h:50-56` |
| `CC_HMAC_CONTEXT_SIZE` 与 `CCHmacContext` | 宏为 `96`，但字段是 `uint32_t ctx[CC_HMAC_CONTEXT_SIZE]`，故 `sizeof(CCHmacContext)` = **384 字节** | `CommonCrypto/CommonHMAC.h:64-67` |
| `kCCPBKDF2` / `CCPBKDFAlgorithm` | `2` / `uint32_t` | `CommonCrypto/CommonKeyDerivation.h:39,43` |
| `kCCPRFHmacAlgSHA1` / `SHA224` / `SHA256` / `SHA384` / `SHA512` | `1` / `2` / `3` / `4` / `5` / `CCPseudoRandomAlgorithm`=`uint32_t` | `CommonCrypto/CommonKeyDerivation.h:47-55` |
| `CCKeyDerivationPBKDF` 原型 | `int CCKeyDerivationPBKDF(CCPBKDFAlgorithm, const char *, size_t, const uint8_t *, size_t, CCPseudoRandomAlgorithm, unsigned, uint8_t *, size_t)`（返回 `int`） | `CommonCrypto/CommonKeyDerivation.h:96-98` |
| `CCHmac*` 返回类型 | 全部 `void`（`CCHmac` 在 `CommonHMAC.h:149`） | `CommonCrypto/CommonHMAC.h:79,97,122,149` |
| `res_9_dn_expand` / `res_9_dn_skipname` 原型 | 由 `resolv.h` `#define dn_expand res_9_dn_expand` / `dn_skipname` 映射：`int (const u_char *, const u_char *, const u_char *, char *, int)` 与 `int (const u_char *, const u_char *)` | `resolv.h:362-363,425,444` |

---

## 2. 任务 1：CommonCrypto 语义与实现设计（OpenSSL 4.1.1 后端）

### 2.1 算法范围与严格参数拒绝

- 仅实现 AES（`kCCAlgorithmAES == kCCAlgorithmAES128 == 0`）且 `keyLength ∈ {16, 24, 32}`；`op` 仅接受 `kCCEncrypt(0)` / `kCCDecrypt(1)`。DES/3DES/CAST/RC4 等其余算法一律显式返回 `kCCParamError`，绝不把其他算法糊弄成 AES。`options` 只允许 `kCCOptionPKCS7Padding | kCCOptionECBMode` 两位，出现任何未知标志位（如 `0x4`、`0x8000`）返回 `kCCParamError`。
- 密钥长度非法（0、15、17、20 等）、`key == NULL`、`dataIn == NULL` 且 `dataInLength != 0` 均返回 `kCCParamError`（一次性函数在入口处先把 `*dataOutMoved` 置 0，前提 `dataOutMoved != NULL`；空指针 `dataOutMoved` 从不解引用）。
- 所有 `wrap_*` 入口都捕获 C++ 异常并返回 `kCCMemoryFailure`（指针返回类捕获后返回 `NULL`，`void` 返回类直接返回），**不会让 C++ 异常跨出来宾调用帧**。临时 `EVP_CIPHER_CTX*` 使用 `std::unique_ptr`（自定义 deleter）管理，分配失败/异常无泄漏。

### 2.2 IV、模式、填充与一次性缓冲契约（`CCCrypt`）

- **CBC（默认）**：`iv != NULL` 时传 16 字节 IV；`iv == NULL` 按 SDK 注释（`CommonCryptor.h` `CCCrypt`/`CCCryptorCreate` 参数说明：“a NULL (all zeroes) IV will be used”）显式使用全零 16 字节 IV，绝不依赖 OpenSSL 未初始化 IV。来宾测试验证了 `iv=NULL` 与全零 IV 密文逐字节相同、非零 IV 密文不同。
- **ECB（`kCCOptionECBMode`）**：完全忽略 `iv`（传非 NULL 随机 IV 与传 NULL 结果一致，已测）。
- **无填充（未设 PKCS7 位）**：`dataInLength` 非 16 倍数返回 `kCCAlignmentError`（SDK 注释：`CommonCryptor.h` `CCCrypt`/`CCCryptorFinal` 的 `kCCAlignmentError` 说明），不触碰输出缓冲，`dataOutMoved=0`。
- **解密长度非法**：`op=kCCDecrypt` 且 `dataInLength` 非 16 倍数返回 `kCCAlignmentError`；PKCS7 解密 0 字节密文（不存在合法填充块）返回 `kCCDecodeError`。
- **容量不足的事务性语义**：先在一次性的本地 `std::vector<uint8_t>` 临时缓冲内完成全部 `EVP_CipherUpdate`（按 64 KiB 分块，规避 OpenSSL `int` 长度截断）与 `EVP_CipherFinal_ex`。只有成功后确认 `dataOutAvailable >= 实际输出字节数` 且（有字节时 `dataOut != NULL`）才整体 `memcpy` 交付。
  - 容量不足或 `dataOut == NULL`（当有输出字节时）返回 `kCCBufferTooSmall`，**输出缓冲一个字节都不改**，且按 SDK `CCCrypt` 注释（“the required buffer space is returned here”）把 `*dataOutMoved` 设为**所需实际字节数**（非 NULL 才写）。增大缓冲重试同一输入可直接成功。
  - 解密坏 PKCS7 填充或错误密钥（已用 CBC 性质构造 100% 确定性坏填充：`P2[15] ^= 0xff` 使填充字节 `0x01` 变为 `0xfe`）返回 `kCCDecodeError`，`dataOutMoved=0`，**调用方输出缓冲的哨兵字节 100% 未被写入任何脏明文**。

### 2.3 流式 cryptor 状态、事务性与句柄安全

- 句柄：`CryptorHandle`（含 `EVP_CIPHER_CTX *ctx`、`op`、`options`、`keyLength`、`key[32]`、`totalIn`、`totalOut`、`finalized`），通过 `new(std::nothrow)` 分配。全局 `std::mutex` + `std::unordered_set<void*> g_liveCryptors` 登记活跃句柄；所有 `Update/Final/GetOutputLength/Release/Reset` **先查集合再解引用**（NULL、已释放指针、伪造野指针如 `0x100` 都不会被解引用）。
  - `CCCryptorRelease`：成功释放返回 `kCCSuccess`；重复 Release、释放后再次操作、NULL 或野指针一律安全返回 `kCCParamError`，绝不 double-free。为彻底消除释放与并发查询间生命周期竞争，操作全程持锁（SDK `CommonCryptor.h` 本身规定同一 cryptor 单线程使用，跨不同 cryptor 的并发亦安全）。
- 事务性 `CCCryptorUpdate` / `CCCryptorFinal`：
  - 用 `EVP_CIPHER_CTX_dup(h->ctx)` 克隆状态到临时 `tmp`，输出也写入本地 `std::vector`（Update）或栈上 64 字节缓冲（Final，AES 块仅 16B）。OpenSSL 4.1.1 对 AES-CBC/ECB 的 `EVP_CIPHER_CTX_dup` 与内部缓冲复制已实测完全正常。
  - 仅当输出实际字节数 `<= dataOutAvailable`（且非空时 `dataOut != NULL`）才把 `h->ctx` 替换为 `tmp`、提交计数器并拷贝输出。若容量不足返回 `kCCBufferTooSmall`（`*dataOutMoved` 返回本次所需实际输出字节数），**原 `h->ctx` 状态完全不变**。
  - 已专门测试：`Update` 用 2 字节小容量失败后输出缓冲哨兵不变、随后用 `GetOutputLength` 给出的容量对**同一段 37 字节输入重试成功**，最终拼接结果与干净一次运行及一次性 `CCCrypt` **逐字节相等**；`CCCryptorFinal` 同样测试了 4 字节容量返回 `kCCBufferTooSmall`（`dataOutMoved=16`、缓冲未改）后再次 `Final` 成功。
- `CCCryptorFinal` 完成后置 `finalized=true`。除 `kCCBufferTooSmall`（按 SDK 文档唯一不消耗状态的可重试错误）外，参数/对齐/解码错误后的 cryptor 视为终结，再次 `Update` 或 `Final` 返回 `kCCParamError`（重复 Final 亦返回 `kCCParamError`，已在报告中明示规则；成功 `Final` 后 `Release` 正常）。
- `CCCryptorGetOutputLength(ref, inputLength, final)`：SDK 定义返回**所需最大缓冲空间上界**（`CommonCryptor.h` `@result The maximum buffer space need...`），不要求与实际 `moved` 相等。实测发现 OpenSSL PKCS7 解密会在内部保留最后一个完整块直到 Final 验证填充，其内部缓存字节数是 `totalIn - totalOut`（范围 `0..31`），不能简单取 `totalIn % 16`（实现中曾因这个细节在测试里暴露过一次容量偏小问题，已用 `totalIn - totalOut` 精确计算并回归通过）。
  - 当前公式：`pending = totalIn - totalOut`；`maxUpdate = floor((pending + inputLength)/16)*16`（`final=false` 返回 `maxUpdate`，`final=true` 返回 `maxUpdate + 16`）。它精确等于 OpenSSL 下一次 Update 的最大产出字节数（加密时 0 余量误差、解密时安全上界）且符合 SDK 的 `inputLength + blockSize` 包络规则。来宾在每次不规则块 Update 与 Final 时均按 `GetOutputLength` 分配容量并断言 `moved <= cap`、拼接结果与一次性相等。
- `CCCryptorReset(ref, iv)`：仅 CBC 支持（清掉 pending 数据、重置计数器与 finalized 标志、用原密钥和新 IV（NULL 则为全零）重初始化），返回 `kCCSuccess`；ECB 按 SDK `CommonCryptor.h` 10.13+ 行为说明返回 `kCCUnimplemented`；无效句柄返回 `kCCParamError`。

### 2.4 摘要、HMAC、PBKDF2 实现要点

- **摘要（7 种：MD4、MD5、SHA1、SHA224、SHA256、SHA384、SHA512）**：
  - 一次性签名 `unsigned char *CC_xxx(const void *data, CC_LONG len, unsigned char *md)`，`len` 为 `uint32_t`。全部走 `EVP_DigestInit_ex/Update/Final_ex` 到本地临时缓冲再拷给 `md`（非 deprecated API），成功返回 `md`，失败返回 `NULL`。
  - `_Init/_Update/_Final` 返回 `int`（1 成功 / 0 失败）。来宾固定字节结构体绝不强转成 OpenSSL 结构；用 `std::mutex` 保护的 `std::unordered_map<void*, EVP_MD_CTX*>` side-table（key 为来宾 ctx 地址）。
    - `_Init` 若该地址已有旧 ctx，先释放再建新 ctx（支持“未 Final 重新 Init 不泄漏且清空旧状态”，已专门测试）；`_Update` 查不到表项安全返回 0；`_Final` 先查表、摘除并释放 ctx，再把摘要写入 `md`，重复 `_Final` 或从未 `_Init` 的地址返回 0 不崩溃。
  - **MD4 后端**：OpenSSL 4.1.1 全局默认 provider 不提供 MD4，但系统安装了 `legacy` provider。实现用**私有 `OSSL_LIB_CTX_new()` + `OSSL_PROVIDER_load(lctx, "legacy")`**（`std::call_once` 初始化一次，句柄存于静态变量作为进程期根引用供 LSan 识别为可达）加载 MD4，**完全不改变宿主全局 provider 选择**。MD2 在默认与 legacy provider 中都不存在，故未绑定 `CC_MD2_*`。
- **HMAC（6 种：SHA1、MD5、SHA256、SHA384、SHA512、SHA224）**：全部使用非 deprecated `EVP_MAC` API（`EVP_MAC_fetch("HMAC")` + `EVP_MAC_init/update/final` + `OSSL_PARAM` 指定 digest），一次性 `CCHmac` 用 `EVP_Q_mac`，零 deprecated 警告。流式同样按地址 side-table 管理 `EVP_MAC_CTX*`（支持重 Init 替换、空密钥、超过 block size 的 200 字节密钥、0 字节数据）。无效算法因返回类型为 `void`，实现为安全 no-op（不写 `macOut`），已测不崩溃且缓冲哨兵不变。
- **PBKDF2 `CCKeyDerivationPBKDF`**：仅接受 `kCCPBKDF2(2)` 与 PRF `1..5`（支持全部 5 种 PRF：SHA1/SHA224/SHA256/SHA384/SHA512），用非 deprecated `PKCS5_PBKDF2_HMAC` 先派生到临时 vector 成功后再 `memcpy` 到调用方。拒绝条件（返回 `kCCParamError`，即非 `kCCSuccess`）：`rounds==0`、`rounds > 10,000,000`（防溢出与测试卡死）、`derivedKeyLen==0` 或超 `INT_MAX`、`passwordLen/saltLen` 超 `INT_MAX`、指针为 NULL 但对应长度非 0、未知算法或 PRF。`rounds=0`、`dkLen=0`、`dk=NULL`、非法 PRF/算法/盐指针均在来宾测试断言返回非成功。

---

## 3. 测试向量来源与实测结果

### 3.1 独立预期来源（不靠被测代码自证）

`tests/compat/cryptoextra/gen_expected.py` 在 `run.sh` 每次运行时生成 `$work/gen/expected_vectors.h`：

- **摘要**：MD5/SHA1/SHA224/SHA256/SHA384/SHA512 预期全部由 Python 标准库 `hashlib` 计算；MD4 由纯 Python RFC 1320 参考实现计算（先断言通过 RFC 1320 已知向量 `"" -> 31d6cfe0...`、`"abc" -> a448017a...`），并在运行时与 `openssl dgst -md4 -provider legacy -provider default -binary` CLI 输出交叉比对一致。长度覆盖全部关键填充边界：`0, 1, 3, 55, 56, 57, 63, 64, 65, 119, 120, 127, 128, 129, 1000` 共 15 种 × 7 算法 = **105 组**，每组既测一次性也测不规则多段 `Init/Update/Final`（共 210 次逐字节比对，另加 7 算法重 Init 覆盖测试）。
- **HMAC**：预期由 Python `hmac.new` + `hashlib` 独立计算，并对 RFC 4231 Test Case 1（HMAC-SHA256）已知 hex 做固定断言。6 算法 × 5 种密钥长度（`0, 3, 64, 65, 200`）× 3 种数据长度（`0, 55, 1000`）= **90 组**，每组同时测 `CCHmac` 与 `CCHmacInit/Update/Final`。
- **PBKDF2**：预期由 Python `hashlib.pbkdf2_hmac` 独立计算；生成时固定断言 RFC 6070 向量（`c=1` -> `0c60c80f...`、`c=2` -> `ea6c014d...`）与 RFC 7914 PBKDF2-HMAC-SHA256 向量（`"passwd"`/`"salt"`/`c=1` -> `55ac046e...`）。19 组参数覆盖 PRF 1..5、`dkLen ∈ {20, 37, 64}`（含非块整数倍）、中文 UTF-8 密码 `"密码测试🔑"`、空盐与正常盐、rounds `1/2/123/4096`，全部逐字节相等。
- **AES**：预期密文全部由宿主 `openssl enc -aes-{128,192,256}-{cbc,ecb}` CLI（无填充加 `-nopad`，PKCS7 不加 `-nopad`）独立生成，并在 Python 内再用 `openssl enc -d` 反向解密断言还原原始输入。覆盖 AES-128/192/256 × CBC/ECB × PKCS7开/关 × 长度 `0/16/100/4097` 共 **48 个向量**（无填充且非 16 倍数的用例按预期断言 `kCCAlignmentError` 且输出零改动）。同时做每个用例的来宾解密 `expected -> 原始输入` 验证。另有 `iv=NULL` 等价全零 IV、ECB 忽略非 NULL IV、错误参数、容量不足哨兵保护、坏填充零明文泄漏、不规则流式块 `{1,7,17,64,3,129,2,33,100}` 拼接与一次性一致、小缓冲失败后换大缓冲重试状态完全未损、句柄释放后/重复释放/野指针/重复 Final 安全报错测试。
- **libresolv 离线**：手工构造 DNS wire 报文，覆盖：
  - 普通压缩指针 `c0 0c` 解出 `www.example.com`（`dn_expand` 返回 2，未压缩名返回 17，`dn_skipname` 分别返回 2 与 17）；
  - 多级链式压缩指针（指针 -> 含指针的名字 `04mail c0 10` -> `c0 3c` 指针再指过去）解出 `mail.example.com`（分别返回消耗字节 2 与 7）；
  - 根标签 `0x00` 解出 `"."`（返回 1）；
  - 特殊字符转义：标签内 `.` 与 `0x01` 解出 `a\.\001.com`（`dn_expand` 返回 9）；
  - 输出缓冲太小返回 `< 0`；
  - 恶意输入连续 50 轮：自环指针（`c0 0c` 指自身）、互指循环（12<->16）、越界跳转指针（`c0 fe` 超出 `eomorig`）、标签长度截断、半字节压缩指针 `0xc0` 截断、非法扩展标签类型字节 `0x40`、NULL 指针/0 长度参数——全部快速返回负值不挂死、不崩溃（在 `timeout -k 2 10` 内完成）。
- **负例未绑定测试（证明强导入拒绝且无网络解析）**：合成带目标 install-name 和额外未绑定导出项的临时 `.tbd` 链接负例 Mach-O 程序，用真实 `macho-run` 验证以下 4 项在 `main` 之前即失败，退出码均为 **126**、诊断同时包含 `missing import`、安装名与精确符号名：
  1. `/usr/lib/libresolv.9.dylib` 的 `_res_9_search`（证明网络 DNS 函数未被绑定）
  2. `/usr/lib/libresolv.9.dylib` 的 `_dns_parse_resource_record`
  3. `/usr/lib/libSystem.B.dylib` 的 `_CC_MD2_Init`
  4. `/System/Library/Frameworks/Accelerate.framework/Versions/A/Accelerate` 的 `_vU256Add`

  其中第 1、2 项同时证明了：因为我们在 `bindings` 中添加了 `"/usr/lib/libresolv.9.dylib"` 的 `BIND` 行，loader 的 `provides_library("/usr/lib/libresolv.9.dylib")` 自动返回 true，库不再被判为 `unsupported library`，而是进入内建符号解析并按预期拒绝未绑定符号——无需改动 loader 或 `compat/Makefile` 的库白名单。

### 3.2 调试过程中真实发现并修复的问题（透明记录，非跳过）

1. 首版 `cipher_update_chunks` 用栈上 `uint8_t stackBuf[256]` 接收单次最多 `1<<20` 字节的 `EVP_CipherUpdate` 输出，导致来宾 4097 字节用例触发栈溢出段错误（rc=139）。通过 gdb 直接从父进程 `run` 定位后改为按 64 KiB 分块 + 动态分配的 `kChunk + 32` 字节堆缓冲，彻底修复，并在后续 GCC/Clang 双 runner 及 ASan/LSan 下全部通过。
2. `GetOutputLength` 初版在 `pending` 计算上忽略了 OpenSSL PKCS7 解密保留完整尾块的特性且小输入公式有 `size_t` 下溢风险；通过来宾测试暴露后改为精确记录 `totalOut` 并用 `pending = totalIn - totalOut` 计算 `(pending + inputLength)/16*16`，加密与解密（含 PKCS7）的容量上界在所有不规则块测试下均正确。

---

## 4. 绑定符号清单（安装名 + Mach-O 符号 + 行为测试状态）

`bindings.txt` 共 **42 行** `BIND(...)`（缩进 4 空格，完整安装名字符串字面量，末尾带逗号，可 strip 后粘贴进 `bindings[]`）。对应函数均在 `namespace guest_crypto` 下。下表 **42 个绑定符号全部经过来宾行为测试**（“仅静态绑定”数为 0）。

### 4.1 `/usr/lib/libSystem.B.dylib`（40 个，全部已行为测试）

| Mach-O 符号 | wrapper (`guest_crypto::`) | D5 Word 37 强导入之一？ | 行为测试覆盖 |
|---|---|---|---|
| `_CCCrypt` | `wrap_CCCrypt` | 是 | 是（48 矩阵+IV/参数/容量/坏填充） |
| `_CCCryptorCreate` | `wrap_CCCryptorCreate` | 是 | 是（含错误参数、重置） |
| `_CCCryptorUpdate` | `wrap_CCCryptorUpdate` | 是 | 是（不规则块+小缓冲事务性重试） |
| `_CCCryptorFinal` | `wrap_CCCryptorFinal` | 是 | 是（填充/对齐/解码/小缓冲重试） |
| `_CCCryptorGetOutputLength` | `wrap_CCCryptorGetOutputLength` | 是 | 是（每次 Update/Final 容量来源） |
| `_CCCryptorRelease` | `wrap_CCCryptorRelease` | 是 | 是（正常/重复/NULL/并发双释放） |
| `_CCCryptorReset` | `wrap_CCCryptorReset` | 否（额外补齐） | 是（CBC 重 IV 成功、ECB 返回 `kCCUnimplemented`） |
| `_CCHmac` | `wrap_CCHmac` | 是 | 是（90 组向量+非法算法安全 no-op） |
| `_CCHmacInit` | `wrap_CCHmacInit` | 是 | 是（90 组流式+重 Init） |
| `_CCHmacUpdate` | `wrap_CCHmacUpdate` | 是 | 是（分段喂入） |
| `_CCHmacFinal` | `wrap_CCHmacFinal` | 是 | 是（输出逐字节比对） |
| `_CCKeyDerivationPBKDF` | `wrap_CCKeyDerivationPBKDF` | 是 | 是（19 组向量+6 组错误参数） |
| `_CC_MD4` / `_Init` / `_Update` / `_Final`（4 个） | `wrap_CC_MD4` 等 | Init/Update/Final 3 个是；一次性 `_CC_MD4` 否 | 全部 4 个已行为测试 |
| `_CC_MD5` / `_Init` / `_Update` / `_Final`（4 个） | `wrap_CC_MD5` 等 | 是（4 个全是） | 全部已行为测试 |
| `_CC_SHA1` / `_Init` / `_Update` / `_Final`（4 个） | `wrap_CC_SHA1` 等 | 是（4 个全是） | 全部已行为测试 |
| `_CC_SHA224` / `_Init` / `_Update` / `_Final`（4 个） | `wrap_CC_SHA224` 等 | 仅 `_Final`、`_Update` 在 D5（另 2 个额外） | 全部 4 个已行为测试 |
| `_CC_SHA256` / `_Init` / `_Update` / `_Final`（4 个） | `wrap_CC_SHA256` 等 | 是（4 个全是） | 全部已行为测试 |
| `_CC_SHA384` / `_Init` / `_Update` / `_Final`（4 个） | `wrap_CC_SHA384` 等 | 仅 `_Final`/`_Init`/`_Update` 3 个在 D5（一次性额外） | 全部 4 个已行为测试 |
| `_CC_SHA512` / `_Init` / `_Update` / `_Final`（4 个） | `wrap_CC_SHA512` 等 | 仅 `_Final`/`_Init`/`_Update` 3 个在 D5（一次性额外） | 全部 4 个已行为测试 |

### 4.2 `/usr/lib/libresolv.9.dylib`（2 个，均已行为测试）

| Mach-O 符号 | wrapper | D5 Word 强导入之一？ | 行为测试覆盖 |
|---|---|---|---|
| `_res_9_dn_expand` | `wrap_res_9_dn_expand` | 是 | 是（压缩/多级指针/根/转义/小缓冲/6 类恶意报文） |
| `_res_9_dn_skipname` | `wrap_res_9_dn_skipname` | 是 | 是（正常/指针跳过字节数/截断/非法标签） |

Accelerate 框架：本模块**新增 0 个绑定**（见第 6 节原因）。

---

## 5. D5 强导入覆盖统计（静态推断，非 Office 实测）

数据来源：`logs/loader-d5-wsvGuvoU/Word.json` 的 `system_imports`（只读）与 `reports/d5/D5-SYSTEM-LIBRARIES.tsv`。按规则用 Python 筛选 `library == '/usr/lib/libSystem.B.dylib' and symbol.startswith(('_CC', '___CC'))` 得到 37 个符号，`weak=False` 全部 37 个，`bound=True` 基线为 0 个。合并到当前仓库主 `bindings.cpp` 后按安装名 + Mach-O 符号静态推断（未运行 Office，也不代表运行时所有代码路径不依赖未支持边界）：

| 库 / 分组 | Word.json 强导入总数 | 基线已绑强导入 | 本模块新增绑定覆盖的 D5 强导入 | 合入后静态覆盖 | 仍未绑定强导入 |
|---|---:|---:|---:|---:|---|
| `libSystem.B.dylib` CommonCrypto（`_CC`/`___CC`） | 37（另弱导入 0） | 0 | **34** | **34/37（91.9%）** | `_CC_MD2_Init`、`_CC_MD2_Update`、`_CC_MD2_Final`（3 个，负例已验证仍报 missing import） |
| `Accelerate` | 10 | 7（7 个 `vImage*`） | 0 | **7/10**（Word/Excel/PowerPoint 三表皆 7/10，与基线一致） | `_vU128FullMultiply`、`_vU256Add`、`_vU256Divide`（ABI 未证实，保守保留阻塞） |
| `libresolv.9.dylib`（Word） | 5 | 0 | **2** | **2/5（40%）** | `_res_9_search`、`_dns_parse_resource_record`、`_dns_free_resource_record` |

补充说明：
- 本模块 `libSystem.B.dylib` 下绑定总数为 40：34 个覆盖上述 D5 Word 强导入，另 6 个为非 D5 Word 37 列表的补齐接口（`CCCryptorReset`、`CC_MD4`、`CC_SHA224`、`CC_SHA224_Init`、`CC_SHA384`、`CC_SHA512`），同样全部行为测试。
- `libresolv.9.dylib` 在 D5 TSV 中 Excel 与 PowerPoint 各记录 2 个强导入（`Word.json` 不含 Excel/PowerPoint 明细，本任务未去扫描其他 Office 二进制），因此这 2/5 的精确数字只针对 Word；若 Excel/PowerPoint 的 2 个恰为 `dn_expand/dn_skipname` 则其静态覆盖也为 2/2，但此处不作未核实推断。
- CommonCrypto 未覆盖的 MD2：本机 OpenSSL 4.1.1 `openssl list -digest-algorithms` 无 MD2，实测 `EVP_Q_digest(..., "MD2", ...)` 返回 0（即使私有 legacy libctx 内也返回 0），因此拒绝伪造 MD2 实现。

---

## 6. 任务 2 结论：Accelerate 3 个符号保持未绑定（ABI 未证实）

按说明书用 `grep -rn "vU128FullMultiply\|vU256Add\|vU256Divide" upstream/darling/Developer upstream/darling/src/external/ /usr/include` 以及全量 `upstream/`、`/usr` 搜索，结果只有两处：
- `upstream/darling/src/frameworks/Accelerate/vecLib/vMisc/include/libvMisc/libvMisc.h:358,365,367`：`void* vU128FullMultiply(void);`、`void* vU256Add(void);`、`void* vU256Divide(void);`
- 对应 `libvMisc.c:1308,1350,1362`：函数体仅 `puts("STUB: ... called")` 的自动生成的 GPL 桩。

这两份 Darling 声明明显是自动生成的占位符（参数列表写成 `void`、返回 `void*`），**不是真实苹果 SIMD 接口签名**；捆绑的 10.15 SDK `Accelerate.framework`/`vecLib`/`simd` 头文件中没有这 3 个函数声明，也没有 `vU128`/`vU256` 类型定义。无法从权威头文件区分候选 ABI（例如 128 位结果按值在 XMM 返回 vs `sret` 隐式内存返回指针；`vU256Add` 是 `(vU256, vU256)` 按值（256 位非 AVX 向量在 SysV 走内存间接引用）还是指针参数等）。按任务铁律“ABI 无法从可信依据确认时不要冒险绑定”，全部 3 个保持未绑定，`AccelerateExtra.tbd` 仅保留根 `Accelerate.tbd` 原有 12 个导出符号并测试与根合并无损。未执行这 3 个函数的运算测试（无测试，如实标注未执行），只验证了它们强导入仍被 loader 以 rc=126 `missing import` 安全拒绝。未来若获得真实 macOS 新版 SDK `vecLib` 头文件或对应版本 Mach-O 调用方反汇编，再按确认 ABI 实现与测试。

---

## 7. 任务 3 结论：`libresolv.9.dylib` 离线子集与未支持项

- 已实现并绑定（位于 `"/usr/lib/libresolv.9.dylib"` 安装名下）：
  - `res_9_dn_expand`：薄包装宿主 BIND `ns_name_uncompress(msg, eomorig, src, dst, dstsiz)`（`libresolv`，链接 `-lresolv`，纯离线字符串解压，绝不触发 DNS 网络）。参数前置检查拒绝 NULL、`dstsiz <= 0`、`src` 不在 `[msg, eomorig)` 内（返回 `-1`）。返回语义与 macOS BIND `dn_expand` 一致：**成功返回在原始报文中消费的压缩源字节数**（完整 `www.example.com` 为 17、单压缩指针为 2、根为 1），失败返回 `-1`（包括压缩指针循环、`src` 偏移越界、标签/指针越出 `eomorig`、目标缓冲不足）；根展开字符串为标准 `"."`；特殊字符按 BIND 规则转义（`.` -> `\.`，不可打印字节 `0x01` -> `\001`）。
  - `res_9_dn_skipname`：薄包装宿主 `ns_name_skip(&p, eom)`，成功返回跳过的原始字节数 `p - comp_dn`（指针为 2），失败返回 `-1`。它只扫描标签长度不跟随压缩指针，因此结构上不可能因指针自环而死循环；同时实测拒绝截断标签、单字节半截指针和 `0x40` 非法标签类型。
- **未绑定项与明确理由**：
  1. `_res_9_search`：会触发真实 DNS 网络查询，按离线首版要求**拒绝绑定**（负例测试确认含它的强导入程序 rc=126 失败）。
  2. `_dns_parse_resource_record`、`_dns_free_resource_record`：在捆绑 SDK 的 `<dns.h>`、`<resolv.h>` 及整个 `usr/include` 中用 `grep` 均找不到原型声明，也找不到 `struct dns_resource_record` 结构体定义（它们属于 macOS libresolv 私有 SPI 头而非当前 SDK 公共头）。在缺少精确字段布局依据时不猜结构偏移、不做强转，故**不绑定**（负例测试确认 missing import）。
- 风险/边界：`dn_expand` 失败时宿主 `ns_name_uncompress` 可能在 `dst` 留下部分已写入文本，调用方必须以返回值 `< 0` 为准（SDK 本身亦如此约定）；`libresolv` 依赖宿主 `libresolv.so` 中的 BIND `ns_name_*` 符号（本机 `/usr/lib/libresolv.so` 已具备并实测）。

---

## 8. 精确合入片段（供主集成者）

### 8.1 `compat/Makefile`

只需两处最小改动（无需任何 OpenSSL deprecation 豁免或额外 `CFLAGS`）：

1. 在 `OBJS` 定义之后、链接规则之前加一行（或直接合并进现有 `OBJS` 列表）：

```make
OBJS += $(OUT)/crypto_extra.o
```

2. 在 `$(OUT)/macho-run: $(OBJS)` 的链接命令末尾追加 `-lcrypto -lresolv`（默认 `$(OUT)/%.o: %.cpp` 规则已带 `-std=c++17`（来自 `LLVM_CXXFLAGS`）和 `-fexceptions`，可直接编过且零警告）。

链接行完整改后尾部示例：

```make
	$(CXX) $(LDFLAGS) -o $@ $^ $(LLVM_LIBS) -lz -lsqlite3 $(shell $(PKG_CONFIG) --libs libxml-2.0) $(PDF_LIBS) $(PNG_LIBS) $(ICU_LIBS) $(CT_LIBS) -ljpeg -lm -pthread -lcrypto -lresolv
```

前提：宿主装有 OpenSSL 4（本机 `pkg-config --modversion openssl` = 4.1.1）开发头文件（`/usr/include/openssl/...`，默认搜索路径无需额外 `-I`）、`-lcrypto`，以及宿主的 `libresolv` 与 OpenSSL `legacy` provider 动态模块（本机均存在，MD4 测试已实测加载成功）。若未来移植到缺少 `legacy` provider 模块的宿主，MD4 的 `_Init`/一次性会因取不到 MD4 `EVP_MD` 返回失败而暴露，不会静默产出错误哈希。

### 8.2 `compat/bindings.cpp`

1. 头部 `#include` 区加入：

```cpp
#include "crypto_extra.h"
```

2. 把 `tests/compat/cryptoextra/bindings.txt` 的全部 42 行原样加入 `bindings[]`（示例前后几行，完整以 `bindings.txt` 为准）：

```cpp
    BIND("/usr/lib/libSystem.B.dylib", "_CCCrypt", &guest_crypto::wrap_CCCrypt),
    BIND("/usr/lib/libSystem.B.dylib", "_CCCryptorCreate", &guest_crypto::wrap_CCCryptorCreate),
    // ... 其余行原样位于 tests/compat/cryptoextra/bindings.txt ...
    BIND("/usr/lib/libresolv.9.dylib", "_res_9_dn_expand", &guest_crypto::wrap_res_9_dn_expand),
    BIND("/usr/lib/libresolv.9.dylib", "_res_9_dn_skipname", &guest_crypto::wrap_res_9_dn_skipname),
```

- 无需在 `compat/include` 安装新头文件：实现只 include 自己的 `compat/crypto_extra.h`（与 `compat/` 同目录直接 include 即可）。`crypto_extra.cpp` 自己 include `<arpa/nameser.h>`、`<openssl/...>` 等宿主头，不与 macOS SDK 头冲突。
- `provides_library("/usr/lib/libresolv.9.dylib")` 由现有循环扫描 `bindings[]` 自动变成 true（无需改 `loader.*`）。
- 未修改根 `tests/compat/libSystem.tbd` 或 `tests/compat/Accelerate.tbd`。`tests/compat/cryptoextra/libSystemCrypto.tbd` 是提交时生成的自包含超集副本（根 304 + 40 = 344 个符号，单行 `symbols: [ ... ]` 格式），`run.sh` 每次运行还会从当前根 `.tbd` + `bindings.txt` 在临时目录动态重新合并，根 `libSystem.tbd` 以后增减符号都不会使本测试陈旧。

### 8.3 测试复现命令

```bash
# 私有快照与私有构建（本任务已执行完成，结果在 logs/agent-O/）
bash logs/prepare-agent2.sh O   # 若目录已存在会报错退出，按脚本设计只跑一次
# （私有 Makefile / bindings.cpp 修改见上文，私有副本位于 logs/agent-O/compat-src）
make -C logs/agent-O/compat-src OUT="$PWD/logs/agent-O/out-gcc" CC=gcc CXX=g++ -j2
make -C logs/agent-O/compat-src OUT="$PWD/logs/agent-O/out-clang" CC=clang CXX=clang++ -j2

# 两套私有 runner 分别跑测试
bash tests/compat/cryptoextra/run.sh "$PWD/logs/agent-O/out-gcc/macho-run"
bash tests/compat/cryptoextra/run.sh "$PWD/logs/agent-O/out-clang/macho-run"
```

主集成者合入 `Makefile` 和 `bindings.cpp` 并用 GCC/Clang 重建默认或私有 runner 后，直接运行 `bash tests/compat/cryptoextra/run.sh <新runner绝对路径>` 即可（不传参数默认用 `build/compat/macho-run`）。当前仓库未合入前的旧 `build/compat/macho-run` 因为尚无这 42 个导出，会在 `--exports` 核对步骤报缺符号失败——这是符合预期的合入前基线差异。

---

## 9. 未支持边界汇总（防止误用）

1. 对称加密仅支持 AES-128/192/256 的 CBC 与 ECB，PKCS7 或无填充；不支持 DES/3DES/CAST/RC2/RC4/Blowfish、AES-GCM/CTR/CCM 等 AEAD/流模式（未绑定相关函数）。不支持 `CCCryptorCreateFromData`（未绑定）。同一块密码 `CCCryptorUpdate` 的调用方缓冲在容量不足返回 `kCCBufferTooSmall` 时，`dataOutMoved` 写的是本次所需字节数（CommonCrypto 文档未强制该字段在 Update 错误时的取值，本实现明确此约定并已测）。
2. CommonCrypto 的 `CC_MD2_Init/Update/Final` 未实现未绑定（OpenSSL 4.1.1 无 MD2）；`CCMD4`/`MD4` 依赖宿主 OpenSSL `legacy` provider（用私有 `OSSL_LIB_CTX` 隔离加载，不改宿主全局 provider）。
3. 摘要/HMAC 上下文 side-table 若来宾只 `_Init`/`CCHmacInit` 而永不 `_Final` 或重 `_Init`，该表项会保留到进程结束（每条仅一个 OpenSSL ctx，且同一地址重 Init 会替换释放不累积）。这是固定 SDK 上下文结构无法安全内嵌外部指针的标准 side-table 生命周期折中。
4. Accelerate 3 个 SIMD 符号因 ABI 无权威依据未绑定；Accelerate 静态强导入覆盖保持 7/10。
5. libresolv 只绑定 `res_9_dn_expand` 和 `res_9_dn_skipname`；`res_9_search`（禁网络）、`dns_parse_resource_record`/`dns_free_resource_record`（SDK 无结构与原型）未绑定。
6. D5 覆盖统计全部是从 `Word.json` / TSV 推导的**静态导入覆盖推断**，不是真实 Office 启动或文档行为验证。
