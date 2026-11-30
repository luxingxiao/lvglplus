# Beads 项目管理

本项目以 Beads (`bd`) 管任务、依赖、认领和验收，以 beads_viewer (`bv`) 做看板和图分析。代码与任务统一使用 `https://github.com/luxingxiao/lvglplus.git`，不创建额外任务仓库。

## 存储和同步

- 本地：Beads 1.3.4 的 embedded Dolt 数据库；数据库、锁和备份均被 Git 忽略。
- 共享：`git+https://github.com/luxingxiao/lvglplus.git`，原生任务历史存储于远端 `refs/dolt/data`，不直接写受保护的 main。
- 版本化配置和查看快照：`.beads/config.yaml`、`metadata.json`、`issues.jsonl` 随代码 PR 管理。JSONL 是 bv 的兼容导出，不是完整数据库备份，也不是第二个可直接编辑的任务源。
- 本轮使用已安装的 bd 1.3.4、bv 0.26.0 验证；不要把新版 bd 的 `sync` 当作旧版 JSONL-only 命令。升级后需重新验证原生同步和 Viewer 兼容。

## Agent 开工前必须执行

```sh
pnpm beads:start
bd show <task-id>
bd update <task-id> --claim
```

start 依次初始化缺失的本地数据库、`bd sync --no-adopt --json`、导出最新 JSONL、加载 `bd prime`、列出 ready 任务和 `bv --robot-triage`。首次 clone 的初始化会从已有远端 Dolt 历史恢复，禁止 force/reinit/discard-remote。

同步失败应停止依赖任务状态的工作并报告原因，不能继续按旧任务表认领。离线工作必须有用户明确指示，并在交接中说明尚未同步。`bd sync` 会处理可合并的历史；无法解决的冲突不得用强推掩盖。

Codex SessionStart/UserPromptSubmit、Claude SessionStart、Cursor sessionStart 均已接入同步入口。工具是否加载项目 hooks 取决于本地客户端与信任设置；Codex 启用配置后需重新载入会话。**无论 hook 是否执行，AGENTS.md 都要求手动确认 start 成功**。配置不能保证所有 Agent 客户端都强制执行。

## 人工查看与日常管理

```sh
pnpm beads:view         # 同步后打开 bv TUI，仅供人工终端
pnpm beads:triage       # Agent 使用的非交互 JSON 分析
bd create '任务标题' --type task --priority 2 --description '目标、范围和验收条件'
bd dep add <blocked-id> <blocker-id>
bd update <id> --notes '实现进展、验证证据、PR 链接或阻塞原因'
bd close <id> --reason '验收证据与完成说明'
pnpm beads:sync         # 原生同步并刷新查看快照
```

Agent 不得运行裸 `bv`，避免进入交互 TUI。只有确认验收完成才关闭任务；PR 已提交不等于已合并。发现新工作时先登记任务，不维护平行 Markdown TODO 队列。roadmap.md 保留为功能能力和验证矩阵。

任务变更后导出、同步，并将 JSONL 与有关配置/代码通过 PR 提交。`pnpm beads:export` 只刷新本地视图，**不等于已同步**。任务原生历史可能早于代码 PR 发布，任务 notes 应明确 pending review/merged 等阶段。

## 多 worktree 与安全边界

`scripts/beads.mjs` 根据 git common-dir 使用主 checkout 的唯一任务库；在 worktree 中运行时也不重复初始化。直接调用 bd 时使用 `bd -C <primary-checkout>`。同步脚本不会自动合并代码、提交、推送代码分支或发布网站；这些继续遵循用户授权和代码 PR 规则。

不要在任务描述/导出中存入 token、口令、私有应用源码或敏感附件。认证沿用本机 Git/GitHub 凭据，不将凭据提交到仓库。Beads 原生 Git hooks 保留在 `.beads/hooks/`；不要自动覆盖已有用户自定义 hooks。

## 已验证

2026-11-30：主 checkout 的 Dolt push/sync、独立临时仓库从同一 GitHub remote bootstrap 恢复、bv robot-triage 读取导出均通过。初始台账包含本次配置、五项既有路线图待验收任务，以及媒体扩展尚未集成 main 的跟进任务。TUI 的交互显示未在无头会话中人工验收；Agent/CI 不自动启动 TUI。

官方说明：[Beads](https://github.com/steveyegge/beads)、[beads_viewer](https://github.com/Dicklesworthstone/beads_viewer)。

同步命令设置 60 秒超时，失败不进入任务读取/认领步骤。需要代理的网络环境请在本机设置标准 HTTP_PROXY/HTTPS_PROXY，脚本继承环境但不硬编码代理或凭据。
