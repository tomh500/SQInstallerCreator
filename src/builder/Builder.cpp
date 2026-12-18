#include "SQ/Internal.h"
#include <zstd.h>

namespace sq {
namespace {
// 每个文件一帧，空文件也产生帧。帧边界与清单大小都必须匹配。
void compress(const Manifest& m, File& out, Footer& footer, const Progress& fn) {
    std::unique_ptr<ZSTD_CCtx, decltype(&ZSTD_freeCCtx)> ctx(ZSTD_createCCtx(), ZSTD_freeCCtx);
    require(bool(ctx), "无法初始化 Zstandard", ioError);
    checkZstd(ZSTD_CCtx_setParameter(ctx.get(), ZSTD_c_compressionLevel, m.app.level));
    std::vector<char> input(block), buffer(ZSTD_CStreamOutSize());
    Hash hash;
    Size done = 0;
    for (const auto& [relative, size] : m.files) {
        auto source = relative == remover ? module().parent_path() / L"SQUninstaller.exe" : m.app.source / relative;
        auto lock = pin(source.parent_path());
        File file(source);
        require(file.length() == size, "源文件在构建期间发生变化", conflict);
        checkZstd(ZSTD_CCtx_setPledgedSrcSize(ctx.get(), size));
        Size remaining = size;
        do {
            auto bytes = std::min<Size>(remaining, input.size());
            file.read(input.data(), bytes);
            remaining -= bytes;
            ZSTD_inBuffer in{input.data(), bytes, 0};
            size_t pending;
            do {
                ZSTD_outBuffer output{buffer.data(), buffer.size(), 0};
                pending = ZSTD_compressStream2(ctx.get(), &output, &in, remaining ? ZSTD_e_continue : ZSTD_e_end);
                checkZstd(pending);
                out.write(buffer.data(), output.pos);
                hash.add(buffer.data(), output.pos);
                footer.payloadSize += output.pos;
            } while (in.pos < in.size || (!remaining && pending));
            done += bytes;
            report(fn, done, m.total, "压缩 " + utf8(relative));
        } while (remaining);
    }
    footer.payloadHash = hash.finish();
}
void assemble(const Manifest& m, const Path& runtime, const Path& temp, const Progress& fn) {
    File stub(runtime);
    File out(temp, true);
    Footer footer;
    footer.manifestOffset = stub.length();
    std::vector<char> buffer(block);
    for (Size left = stub.length(); left;) {
        auto n = std::min<Size>(left, buffer.size());
        stub.read(buffer.data(), n);
        out.write(buffer.data(), n);
        left -= n;
    }
    auto text = encode(m).dump();
    require(text.size() <= maxJson, "文件清单超过 16 MiB");
    footer.manifestSize = text.size();
    footer.manifestHash = hashText(text);
    footer.payloadOffset = footer.manifestOffset + text.size();
    out.write(text.data(), text.size());
    compress(m, out, footer, fn);
    out.write(&footer, sizeof footer);
    out.flush();
}
}
void build(const Project& p, const Progress& fn) {
    auto m = validate(p, fn);
    auto locks = pin(p.output.parent_path(), true);
    auto temp = uniquePath(p.output.parent_path());
    auto runtime = module().parent_path() / L"SQRuntime.exe";
    Path branded;
    try {
        // 资源编辑会重排 PE 节。只修改副本，在资源提交后重新量取模板长度，再追加包数据。
        if (!p.iconData.empty()) {
            Path copy = uniquePath(p.output.parent_path()).wstring() + L".exe";
            checkWin(CopyFileW(runtime.c_str(), copy.c_str(), TRUE), copy);
            branded = std::move(copy);
            writeSetupIcons(branded, p.iconData);
        }
        assemble(m, branded.empty() ? runtime : branded, temp, fn);
        if (!branded.empty()) {
            checkWin(DeleteFileW(branded.c_str()), branded);
            branded.clear();
        }
        // 避免误覆盖用户选中的普通程序，只允许替换同 ID 的已有安装包。
        bool replace = fs::exists(p.output);
        if (replace) {
            checkPlain(p.output, false);
            require(inspect(p.output).app.id == p.id, "输出已属于其他项目", conflict);
        }
        report(fn, m.total, m.total, "写入安装包");
        publish(temp, p.output, replace);
    } catch (...) {
        if (!branded.empty()) DeleteFileW(branded.c_str());
        DeleteFileW(temp.c_str());
        throw;
    }
}
}
