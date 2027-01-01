# 横向系统库推进记录：CommonCrypto、libresolv 与 Accelerate 边界（O + 主集成者）

本文件记录方案第 9 节横向系统库中本轮实际推进的一组接口。所有行为测试均在自建 Mach-O 来宾中运行（O 的 AES/摘要/HMAC/PBKDF2/离线 DNS 测试 + 主集成者补的 RFC 1319 MD2 测试），D5 导入覆盖数字为 `历史静态推断`（对 `Word.json` 已存 `system_imports` 与当前 1227 行 `--exports` 求交集），未扫描或运行真实 Office。

## 1. CommonCrypto（位于 `/usr/lib/libSystem.B.dylib`）—— D5 Word 强导入 **37/37** 有行为覆盖

- **O 交付（`compat/crypto_extra.h/.cpp`，42 条 BIND：40 条 CommonCrypto 在 libSystem，2 条在 libresolv）**，用宿主 OpenSSL **4.1.1** 做窄适配：
  - **对称 AES**：`CCCrypt` 一次性与 `CCCryptorCreate/Update/Final/GetOutputLength/Release` 流式；仅支持 AES-128/192/256、CBC（`iv == NULL` 为全零 IV）与 ECB，PKCS7 或无填充。无填充非 16 倍数输入返回 `kCCAlignmentError`；无效算法/keyLength/flags 返回 `kCCParamError`；填充错误返回 `kCCDecodeError` 且不交付脏明文；容量不足返回 `kCCBufferTooSmall` 且**状态事务性不变**（流式 `Update` 用小缓冲失败后换大缓冲重试同一输入结果与一次成功完全一致——用克隆 ctx 预试算保证）。`CCCryptor` 句柄用活跃表防释放后重复释放/野句柄崩溃。
  - **摘要**：MD4（使用隔离的私有 `OSSL_LIB_CTX` 加载宿主 OpenSSL `legacy` provider，不修改宿主全局 provider）、MD5、SHA1/224/256/384/512 一次性与 `_Init/_Update/_Final`（side-table 管理 ctx，不强转 SDK 结构）；与 `hashlib`/KAT 在 0、55、56、57、63、64、65 等填充边界逐字节比对。
  - **HMAC**（SHA1/224/256/384/512 等）与 **PBKDF2**（`CCKeyDerivationPBKDF`：SHA1/SHA256/SHA512 PRF，含中文密码、非整块 dkLen 长度、`rounds=0` 参数错误）与 Python `hmac`/`hashlib.pbkdf2_hmac` 及 RFC 向量逐字节核对。
- **主集成者补的 RFC 1319 MD2（`compat/md2_compat.h/.cpp`，4 条 libSystem 绑定：`_CC_MD2_Init/_Update/_Final/_CC_MD2`）**：
  - OpenSSL 4 不再提供 MD2，O 保守未绑并在负例中测试；MD2 算法公开简单（RFC 1319），主集成者实现自有干净实现（自管理 side-table ctx，`Final` 消耗 ctx 使重复 `Final` 返回 0 且不写缓冲，参数非法返回 0；S 表用脚本从 RFC 1319 表提取并验证为 `0..255` 全排列，附 BSD 表来源许可声明；不复制 GPLv3 的 `ccmd2.c` 代码）。
  - 测试 `tests/compat/md2/run.sh`（已接入 `tests/test_compat.sh`）：7 组公开 KAT 向量（取自本地 OpenJDK `DigestKAT.java`/`CommonDigest` 交叉核对）先经独立 Python MD2 参考实现核验，再对 **414 组**（7 组 KAT + 24 组 0..4096 边界长度 + 350 组随机长度）做来宾一次性与 1/7/16/33 字节不规则流式比对、重复 Final/空指针/未 Init 错误返回检查——GCC 与 Clang 全过；另在宿主全模块 ASan+LSan 下跑了 3 轮 × 500 次循环零泄漏零错误。
  - O 的 `run.sh` 中 `neg_cc_md2_unbound` 负例相应更新为 `neg_cc_fromdata_unbound`（仍未绑定的 `_CCCryptorCreateFromData` 在强导入下 `rc=126 missing import` 拒绝）。
- **覆盖结果**：D5 `Word.json` 中 `libSystem.B.dylib` 的 CommonCrypto 强导入共 **37** 个，当前 **37/37 全部绑定并有行为测试覆盖**（O 的 34 个 + 主集成者的 3 个 MD2）。O 脚本打印的 `libSystem_CommonCrypto_strong_bound_by_module=34/37` 是仅统计 O 自己 `bindings.txt` 的口径，合并后全表为 37/37（已核对无重复导出，`--exports` 1227 行 `uniq -d` 为 0）。

### CommonCrypto 使用边界（不夸大）
- 仅 AES-CBC/ECB（不支持 DES/3DES/RC4/Blowfish 等其他 `kCCAlgorithm*`、不支持 AES-GCM/CTR/CCM 等 AEAD 模式与 `CCCryptorCreateFromData`）；MD2/MD4 仅供兼容遗留导入（MD2/MD4 密码学上已弱，不应用于新安全设计）。
- MD4 依赖宿主安装 OpenSSL `legacy` provider 动态模块（本机已存在且实测加载成功；若未来打包到无 `legacy` provider 的环境，MD4 会返回失败而非错哈希——发布前需在目标干净环境核对依赖，或在模块内补纯 C 实现消除运行时 provider 依赖）。
- 摘要/HMAC side-table ctx 若来宾只 `_Init` 从不 `_Final` 会驻留至进程退出（同一地址重 `_Init` 会替换释放，不累积）。

## 2. `libresolv.9.dylib` —— 2/5 强导入绑定，其余 3 个明确不绑（离线边界）

- 已绑定并测试（在 `/usr/lib/libresolv.9.dylib` 安装名下，`provides_library` 因此认可该库）：
  - `res_9_dn_expand`（薄包装宿主 `ns_name_uncompress`）、`res_9_dn_skipname`（包装 `ns_name_skip` 并返回跳过字节数）：测试含压缩指针的多级域名 wire 报文展开精确，以及指针自环、越界指针、非法标签类型（`0x40`）在超时内安全返回错误不挂起。
- 有意未绑定（3 个强导入未满足，因此 D5 `libresolv.9.dylib` 5/5 强加载要求**仍未完全满足**，真实加载会在 `bind` 以 `missing_import` 拒绝）：
  1. `res_9_search`：会发起真实 DNS 网络查询，首版离线要求拒绝绑定（负例测试通过）；
  2. `dns_parse_resource_record`、`dns_free_resource_record`：本机 SDK 公共头文件中找不到原型与 `struct dns_resource_record` 定义（私有 SPI），不猜结构偏移强转（负例测试通过）。
- 静态命中 **2/5**（`历史静态推断`），已有 2/5 行为测试通过。

## 3. Accelerate 剩余 3 个 SIMD 符号 —— 保守未绑定（7/10 不变）

- D5 Word/Excel/PowerPoint 的 Accelerate 强导入均为 10 个：原有 7 个 `vImage*` 已绑定，剩 `_vU128FullMultiply`、`_vU256Add`、`_vU256Divide` 未绑定。
- O 核查本地 SDK 与上游头未找到这 3 个符号的权威函数原型与参数/返回 ABI 定义（256 位参数/返回值在 x86_64 上的传值/间接传址方式对内存安全关键）。在未取得权威声明或未实测确认调用约定前，**拒绝猜测签名绑定**（避免 sret/栈参数错位越界），保持未绑定，负例测试确认导入它们时加载期 `rc=126 missing import` 拒绝。因此三应用 Accelerate 静态强导入保持 **7/10**，库本身已在 `provides_library` 内。

## 4. Security.framework 等其他横向安全服务（未推进，保持开放阻塞）
- `Security.framework`（Word 232 强导入、0 已绑）、`SecurityInterface`、`GSS` 等强框架仍未在 `provides_library` 中（仍在 32 个未认可强必需系统安装名列表内）。钥匙串、代码签名、证书信任与授权服务**不可伪造**（方案 3.3 与第 9 节明令禁止绕过授权、读写现有密钥串），需正常系统集成与单独授权后评估离线/错误传播子集。
