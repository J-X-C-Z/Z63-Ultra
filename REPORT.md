# W1 Owner Decisions 进度（WIP）

- 做到哪：已移植第 7 条（RAW 0x117 仅原厂 SDR/N-Log）、第 3 条（ProRes 422/LT/Proxy 10-bit (MOV) 与右侧色调、剩余时长）及第 5 条菜单短名/帮助主体；第 8 条解隐藏和第 4 条去「返回」行尚未落地。
- 下一步：解决剩余夹具冲突并跑定向测试，移植 unhide6、去掉新增菜单子页「返回」行、给 MiSans HIF 补回「烧」字，核对第 9 条 0x301，随后跑 w1-verify -SkipQemu。
- 备注：收到改由 agy 接手指令，当前改动已作为 WIP 提交到 J-X-C-Z/w1-owner-decisions-20261219，未 push。
- 接手进度（18:48）：检查了工作树与基线状态（分支 J-X-C-Z/w1-owner-decisions @ 6a29cae，未改源码），启动了 w1-verify -SkipQemu（card-core、card-port、all WLM 已编过，host_unittest 运行中）；收到换模型停止指令，已追加进度并提交，未 push。
