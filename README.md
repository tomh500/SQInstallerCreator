# SQInstallerCreator

用 NinaUI 窗口选取 Windows 应用、设置安装选项，再生成自带图形界面和卸载器的单文件 `Setup.exe`。只为当前用户安装，无需管理员权限。

用 Visual Studio 2026 打开 `SQInstallerCreator.sln`，选择 `Debug | x64` 或 `Release | x64`，将 **SQInstallerCreator** 设为启动项目，按 F5。这里使用原生 `.vcxproj` 和 C++23。`main.cpp` 保留了 Nina.cpp 的工程入口，`NINA_MODE=2` 把执行交给各项目的 `app`。

**先看示例**。生成整个 `Release | x64` 解决方案，启动创建器，打开 [Advanced.ninainstaller](examples/HelloNina/Advanced.ninainstaller)，点 **生成安装包**，然后点 **打开安装器**。示例带有粉色 N 图标、许可声明和用户协议。关闭安装窗口即可结束预览。

## 从窗口生成安装窗口

1. 先准备应用的独立发布目录，里面放主程序、依赖 DLL、资源和子目录。不要直接打包桌面、下载目录或整个开发工作区。
2. 在创建器点 **选择主程序** 或把 EXE 拖入窗口。它会使用 EXE 所在目录并填入一组可编辑的默认值。主程序在子目录时，把打包目录改成发布根目录。
3. 核对应用名、版本、发布者和应用 ID。初始发布者使用文件名，ID 来自文件名摘要。给每个应用设置稳定、唯一的 ID，例如 `MyCompany.MyProduct`。
4. 点 **打包文件** 查看扫描结果。在排除规则里填入 `*.pdb;*.ilk;缓存` 后点 **刷新**。多个规则用分号分隔。无路径的规则匹配每一级名称，包含目录的规则匹配相对路径。列表最多展示前 2000 项，文件总数和大小包含卸载器。
5. 设置快捷方式、注册卸载信息和安装后启动。点 **高级选项**，填写默认安装子目录，勾选 **可改路径** 可让用户在安装时浏览其他位置。子目录留空时使用应用名。
6. 点 **选择图片** 导入 PNG、JPG、JPEG 或 BMP，可在右侧预览。生成的 Setup.exe、标题栏、任务栏和安装面板共用这张图片。点 **恢复默认** 移除图片。
7. 在 **软件许可证** 和 **用户协议** 中输入、粘贴或导入 UTF-8 文本。勾选 **作为隐私政策** 可切换第二份文档的标题。两份内容可单独清空。安装时可随时查看全文，也可以直接分别勾选同意。Markdown 以纯文本显示。
8. 点 **生成安装包**。完成后点 **打开安装器** 查看真实的独立安装窗口，点 **输出目录** 找到生成的 EXE。安装要在新窗口中另外确认。

以上步骤无需手写项目文件。**保存项目** 会把图片和条款嵌入 `.ninainstaller`，应用本身仍从发布目录读取。项目文件可通过 **打开项目** 或拖入窗口载入。界面保存绝对路径，手写项目中的相对路径按项目文件所在目录解析。对外分享前请检查本地路径和文档内容。

生成的安装窗口中，点 **浏览** 选择父目录，例如选择 `D:\Apps` 后，示例会显示 `D:\Apps\HelloNina Plus`。可在文本框中编辑最终路径。为避免覆盖文件，最终目录必须尚不存在。

## 文件位置

| 文件 | 用途 |
| --- | --- |
| `out\Release\SQInstallerCreator.exe` | 图形创建器 |
| `out\Release\SQRuntime.exe`、`SQUninstaller.exe` | 创建器用的两个模板，放在创建器旁边 |
| `out\Release\SQInstaller.exe` | 可选命令行工具 |
| `out\Release\publish\HelloNina.exe` | 示例 Win32 应用 |
| `out\Release\dist\Setup.exe` | 用示例项目生成的单文件安装器 |
| `out\Release\dist\HelloNina-Plus-Setup.exe` | 用高级示例生成的安装器 |

可复制 `SQInstallerCreator.exe` 和两个模板作为自用工具。对最终用户只需分发生成的单个安装 EXE，应用自身的依赖需要预先放进发布目录。

## 构建与测试

本机使用 VS 2026 的 MSVC x64、Windows SDK、`VCPKG_ROOT` 下的 `x64-windows-static`。缺少依赖时可用以下命令。第二条使用同级 [NinaUI](https://github.com/tomh500/NinaUI) 仓库的本地 overlay。

```powershell
vcpkg install --classic zstd:x64-windows-static nlohmann-json:x64-windows-static
vcpkg install --classic --editable --overlay-ports=..\NinaUI\ports "ninaui[modern]:x64-windows-static"
```

在 VS 开发者 PowerShell 中可执行下列命令。示例项目默认取 Release 版本。

```powershell
msbuild SQInstallerCreator.sln /m /p:Configuration=Release /p:Platform=x64
.\out\Release\SQInstaller.exe validate .\examples\HelloNina\HelloNina.ninainstaller
.\out\Release\SQInstaller.exe build .\examples\HelloNina\HelloNina.ninainstaller
.\out\Release\SQInstaller.exe build .\examples\HelloNina\Advanced.ninainstaller
.\out\Release\SQInstaller.exe inspect .\out\Release\dist\Setup.exe
pwsh -NoProfile -File .\tests\Integration.ps1 -Configuration Release
```

自动测试先运行 `SQTests.exe` 检查项目读写、图标和长协议控件，再使用随机测试 ID、快捷方式和 HKCU 注册记录验证安装与卸载。使用 PowerShell 7.4 或更新版本。带条款的包仅在审核并接受条款后使用 `--silent --accept-terms`，缺少确认参数会返回 2。

## 当前范围

第一版针对本地固定磁盘上的全新 x64 安装，目标目录必须尚不存在。默认安装到当前用户的 `LocalAppData\Programs\应用名`。同名目录或同 ID 的已有卸载记录会阻止安装。卸载会保留新增及已修改的文件，下次安装应选择新的独立目录。

保持相同的应用 ID，使用新版创建器重新生成安装包。安装器沿用原安装目录和快捷方式选择，高版本提供更新，同版本提供修复，低版本拒绝降级。更新前请退出应用。用户新增的文件和修改过的非程序文件会保留。请使用 `1.2.3` 这样的数字版本号。

目前不支持跨进程崩溃自动恢复、所有用户安装、数字签名、ARM64 或依赖自动下载。最近项目和自动恢复尚未实现。更多实现细节见 [开发说明](docs/开发说明.md)。

## 开源许可

项目使用 [MIT 许可证](LICENSE)。第三方依赖及许可文件见 [NOTICE](NOTICE) 和 [third_party](third_party)。发布安装器时，请保留相应版权及许可声明。打包的应用可独立配置自己的许可证与用户协议。

## AI 贡献者彩蛋

**本项目由 Codex 生成**，使用 tomh500 提供的 Nina.cpp 入口和 NinaUI。**CO 纯粹是为了好玩。**

| 片尾名单 | 出场嘉宾 |
| --- | --- |
| 实际生成代码 | OpenAI Codex |
| 特邀客串 | Claude、腾讯 WorkBuddy、GitHub Copilot、Gemini CLI、Cursor Agent |
| 友情客串 | Qwen Code、DeepSeek、Kimi Code、豆包、通义灵码、文心快码、腾讯 CodeBuddy |
| 加长版片尾 | Cline、Roo Code、Aider、OpenHands、Devin、Windsurf Cascade、TRAE、Kiro、Jules、OpenCode、Goose、Continue、Junie、Amazon Q Developer |

客串名单仅用于这次 README 彩蛋的 `Co-authored-by` 署名。客串使用虚构的 `.invalid` 地址，不代表这些工具参与了开发、审查或为项目背书。
