#include "SQ/Internal.h"
#include <zstd.h>

namespace sq {
void checkZstd(size_t result) {
    if (ZSTD_isError(result)) throw Error(corrupt, ZSTD_getErrorName(result));
}
namespace {
// 签名时证书表的 VirtualAddress 是文件偏移。只允许表前 0..7 个零对齐字节。
Footer locate(File& f) {
    auto length = f.length();
    IMAGE_DOS_HEADER dos{};
    f.read(&dos, sizeof dos);
    require(dos.e_magic == IMAGE_DOS_SIGNATURE && dos.e_lfanew > 0, "无效 DOS 头", corrupt);
    f.seek(dos.e_lfanew);
    IMAGE_NT_HEADERS64 nt{};
    f.read(&nt, sizeof nt);
    require(nt.Signature == IMAGE_NT_SIGNATURE && nt.OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC &&
            nt.OptionalHeader.NumberOfRvaAndSizes > IMAGE_DIRECTORY_ENTRY_SECURITY, "无效 PE 头", corrupt);
    auto cert = nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_SECURITY];
    if (cert.Size || cert.VirtualAddress) {
        require(cert.Size >= 8 && cert.VirtualAddress % 8 == 0 && Size(cert.VirtualAddress) + cert.Size == length,
                "证书表边界错误", corrupt);
        length = cert.VirtualAddress;
    }
    require(length >= sizeof(Footer) + 7, "缺少包尾", corrupt);
    for (Size pad = 0; pad <= (cert.Size ? 7u : 0u); ++pad) {
        Size pos = length - sizeof(Footer) - pad;
        Footer footer;
        f.seek(pos);
        f.read(&footer, sizeof footer);
        if (footer.magic != Footer{}.magic) continue;
        std::array<char, 7> zeros{};
        f.read(zeros.data(), pad);
        require(zeros == std::array<char, 7>{} && footer.version == 1 && footer.bytes == sizeof footer,
                "不支持的包版本或对齐", corrupt);
        // 先验证顺序再做减法，避免不可信长度相加后回绕。
        require(footer.manifestOffset >= Size(dos.e_lfanew) + sizeof nt &&
                footer.manifestOffset < footer.payloadOffset && footer.payloadOffset < pos &&
                footer.manifestSize <= maxJson && footer.manifestSize == footer.payloadOffset - footer.manifestOffset &&
                footer.payloadSize == pos - footer.payloadOffset && footer.payloadSize <= maxData + (1ull << 30),
                "包偏移或大小无效", corrupt);
        return footer;
    }
    throw Error(corrupt, "缺少 SQ 安装数据，请打开构建后的 Setup.exe");
}
}
Package::Package(const Path& path) : file(path), footer(locate(file)) {
    file.seek(footer.manifestOffset);
    std::string data(footer.manifestSize, 0);
    file.read(data.data(), data.size());
    require(hashText(data) == footer.manifestHash, "清单 SHA-256 不匹配", corrupt);
    try {
        manifest = decode(Json::parse(data));
    } catch (const std::exception& e) { throw Error(corrupt, "清单错误: " + message(e)); }
}
void Package::verify(const Progress& fn) {
    file.seek(footer.payloadOffset);
    Hash hash;
    std::vector<char> buffer(block);
    for (Size left = footer.payloadSize; left;) {
        auto bytes = std::min<Size>(left, buffer.size());
        file.read(buffer.data(), bytes);
        hash.add(buffer.data(), bytes);
        left -= bytes;
        report(fn, footer.payloadSize - left, footer.payloadSize, "校验安装包");
    }
    require(hash.finish() == footer.payloadHash, "压缩数据 SHA-256 不匹配", corrupt);
}
Manifest inspect(const Path& path) {
    Package package(path);
    package.verify({});
    return package.manifest;
}
Json Package::extract(const Path& stage, const Progress& fn) {
    file.seek(footer.payloadOffset);
    std::unique_ptr<ZSTD_DCtx, decltype(&ZSTD_freeDCtx)> ctx(ZSTD_createDCtx(), ZSTD_freeDCtx);
    require(bool(ctx), "无法初始化解压器", ioError);
    checkZstd(ZSTD_DCtx_setParameter(ctx.get(), ZSTD_d_windowLogMax, 27));
    std::vector<char> input(block), buffer(block);
    ZSTD_inBuffer in{input.data(), 0, 0};
    Size left = footer.payloadSize, done = 0;
    Json record = encode(manifest);
    // 卸载只需要应用身份、文件及快捷方式，避免把大图和法律文本重复写入本地安装记录。
    record.erase("branding");
    record.erase("legal");
    size_t index = 0;
    for (const auto& [relative, size] : manifest.files) {
        auto path = stage / relative;
        auto locks = pin(path.parent_path(), true);
        File out(path, true);
        Hash hash;
        Size remaining = size;
        size_t pending;
        do {
            if (in.pos == in.size && left) {
                in.size = std::min<Size>(left, input.size());
                in.pos = 0;
                file.read(input.data(), in.size);
                left -= in.size;
            }
            auto before = in.pos;
            ZSTD_outBuffer output{buffer.data(), buffer.size(), 0};
            pending = ZSTD_decompressStream(ctx.get(), &output, &in);
            checkZstd(pending);
            require(output.pos <= remaining && (!pending || output.pos || in.pos != before),
                    "解压长度越界或数据截断", corrupt);
            out.write(buffer.data(), output.pos);
            hash.add(buffer.data(), output.pos);
            remaining -= output.pos;
            done += output.pos;
            report(fn, done, manifest.total, "安装 " + utf8(relative));
        } while (pending);
        require(!remaining, "文件长度不匹配", corrupt);
        record["files"][index++]["sha256"] = hex(hash.finish());
    }
    require(!left && in.pos == in.size, "压缩流存在多余数据", corrupt);
    return record;
}
}
