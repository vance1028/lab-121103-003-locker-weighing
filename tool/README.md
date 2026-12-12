# 离线联调工具 (offline-recon)

C++17 单文件树离线工具，用两套自建 ELF（`endpoint-v1` / `endpoint-v2`）的门磁、
天线（条码）和称重观测，核验多格同时开门的实物交割，并在证据不足时诚实地给出
“无法证明为空 / 无法分辨方向”，而不是猜测。

## 构建

```sh
cd tool
make            # 生成 build/offline-recon（无 g++ 时自动使用 clang++）
```

## 运行

```sh
# 单个场景（normal / boundary），同时跑两套固件并交叉核验
./build/offline-recon reconcile \
    --samples ../samples --scenario boundary \
    --elf1 ../build/endpoint-v1 --elf2 ../build/endpoint-v2 \
    --out reports/boundary.report

# 6000 门架接点 + 两类称重纠正的合成联调（单核、内存/时间预算自检）
./build/offline-recon stress --contacts 6000

# 两个场景 + 压力测试一次跑完
./build/offline-recon all --samples ../samples \
    --elf1 ../build/endpoint-v1 --elf2 ../build/endpoint-v2 --out reports
```

退出码沿用自建端点约定：`0` 成功，`2` 参数错误，`3` 观测表头错误，`4` 观测行
非法，`5` 两套固件/内置模型不一致，`6` 超出资源预算。

## 测试

```sh
./tool_test.sh
```

## 设计要点（与 protocol.md 的对应）

- **区间证据而非点估计。** 每个量（零点、增益、去皮残量、四舍五入 0.6 容差）
  都是闭区间，全部按区间运算传播；证据压不到一个点时区间保持展开，结论降级为
  `indeterminate` / `not-provable-empty`。
- **去皮纪元按 tick 决定。** 某条 3/4 通道读数若实际落在第 2 段校准窗口内，会被
  标记为 `late channel`，而不是错当成第 1 段。同一称重通道、不同去皮阶段的两份
  读数永不相减（`same-channel ... not subtracted`）。
- **每次开关门同一时钟。** 一个门周期只允许用同一校准纪元内的合格读数确认；跨纪元
  时 `same_clock=NO` 且不产生净重。门方向优先由同纪元净力判定，压不定时再由
  tag-witness 实物证据区分 entry / exit；`temporary-lift` 只是台外检查，占用保留，
  方向保持 `indeterminate`。
- **横跨双支点的格。** 301/302 同时压 L/R 两台秤，按 geometry 的 overlap 份额
  分解；去皮包（仅含 6/7 通道、无门磁）被正确识别为校准事件而非门周期，并作为后续
  同通道去皮基线，使每个格的实际重量变化都能追溯到当场有效读数。
- **身份按实物序列，不按短条码。** 118 号短条码同时属于 boxed-J / boxed-K，工具
  以 serial + packet 追踪，枚举所有相容的格位占用（boundary 末态保留 3 种假设：
  全空、boxed-C 在 301、boxed-C 在 302），并区分可承诺整格、可分隔格与不能证明
  为空的范围。同号条码不会让原箱丢失可查位置。
- **承诺台账。** 旧票（old-claims）先播种且永不被歧义重识别作废；hold 锁定候选格、
  管理员独占窗口 [22,38] 内的开柜一律 deferred、过期未领核销、正式签发要求在所有
  仍相容归属下都能与其它未领承诺共同兑现。重复来件/重复 redeem 只回查原票，绝不
  再发一个格号。
- **独立台架不共槽。** L/R/M、上下层夹板与 side-counter 作为独立资源，只有显式
  `empty-certified` 承诺或物理层全假设为空时才宣布空；无身份证据时如实报
  `not-provable-empty`。
- **前台外载荷单独留痕。** inspect-only 的 tared-net 只作台外称量，从不证明格内
  入口；claimed-net 晚到纠正（WPC 46→47）绑定其格位，且只重新核对未兑现预约的
  可用空间。
- **确定性与预算。** 输出无时间戳、键排序、固定精度；6000 接点合成流在单核
  （`sched_setaffinity` 尽力绑定 CPU0）、约 7 MiB RSS、数毫秒内完成，内容摘要
  FNV-1a 跨运行稳定。

## 源码结构

| 文件 | 职责 |
| --- | --- |
| `src/model.*` | 数据模型、区间运算、tick 精确到 0.01、表读取 |
| `src/loader.*` | samples/ 全部 CSV/TSV 的类型化装载 |
| `src/firmware.*` | 拉起两套 ELF、捕获 stdout/退出码，内置等价模型交叉核验 |
| `src/physics.*` | 区间力反演、去皮纪元、门周期判定、占用假设枚举、格重量变化 |
| `src/booking.*` | 预约/hold/改配/到期/连续轮次台账与稳健可兑现性 |
| `src/report.*` | 确定性证据报告与 SUMMARY |
| `src/stress.*` | 6000 接点合成流、单核/内存/时间预算自检 |
