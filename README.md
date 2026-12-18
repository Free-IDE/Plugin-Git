# FreeIDE Git

FreeIDE 的独立 Git 侧栏插件，使用 HuxerUI Lib-Git 的异步接口和宿主的双栏 CodeEdit DiffEditor 标签页。当前验证平台为 Linux ARM64，使用 HuxerUI 0.8.0 和 支持 PanelNotifications 的 FreeIDE Release 插件 SDK。右侧编辑结果保留为独立草稿。

提交、推送结果及操作错误会在窗口右下角显示。点击错误气泡的“查看详情”可阅读完整信息。旧版宿主会在侧栏内显示提示。

打开本地 Git 目录，点击左侧分支图标。在更改列表中点击文件查看差异，使用 + 或 − 暂存或取消暂存。工作区比较暂存区与磁盘，已暂存比较 HEAD 与暂存区。编辑器内未保存的修改需要先保存。外部修改后点击刷新。

提交按钮提交整个暂存区。未配置作者时可输入本次提交的姓名和邮箱。推送前检查目标地址、分支和提交号。默认跟踪已配置的上游分支，没有上游时选择 origin 或唯一远端的同名分支。只支持普通推送。领先和落后数量基于本地跟踪引用，刷新不会主动联网。当前构建支持本地和 HTTPS 传输，未启用 SSH。HTTPS 身份验证使用单次输入的用户名和令牌。

刷新和推送使用带提示的图标按钮。提交图按每页 40 条读取所有引用的历史。点击提交会在主编辑区打开第一个可预览文本文件相对第一父提交的差异。左侧列表中的其他文件会复用同一标签页。工具栏可切换左右对比和统一视图、折叠未改动区域、跳转到上一处或下一处更改。根提交与空树比较。仅支持文本预览，补丁和单个 blob 的读取预算各为 2 MiB。

## 构建和测试

使用 CMake 3.24 或更高版本、Ninja、C++20 编译器、OpenSSL 与 zlib 开发包。设置 HUXERUI_HOME 和 FREEIDE_PLUGIN_SDK，后者指向宿主构建目录下的 plugin-sdk/FreeIDE/Release。首次配置会下载固定版本的 Lib-Git 和 libgit2。已有源码时可传入 FETCHCONTENT_SOURCE_DIR_HUI_GIT 与 FETCHCONTENT_SOURCE_DIR_LIBGIT2。

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
mkdir -p dist
"$FREEIDE_PLUGIN_SDK/hpk" bundle build/packages/freeide-git/Release --output dist/freeide-git.hpk
FreeIDE plugin install "$PWD/dist/freeide-git.hpk" --yes
```

安装后重新启动宿主。分发时附带 [Lib-Git](https://github.com/HuxerUI/Lib-Git/tree/b877690559ae7333791fd5fb6e1e7b23aabfd75f) 的 LICENSE、[libgit2](https://github.com/libgit2/libgit2/tree/v1.9.7) 的 COPYING 和插件 SDK 的 LICENSE-Lib-PluginKit.txt。


推送后，GitHub Actions 分别在 Linux x86-64、Windows x64 和 macOS arm64 上构建插件。每个任务会导出匹配的 FreeIDE SDK，并将 HPK 和许可证上传到该次运行的构建产物中。
