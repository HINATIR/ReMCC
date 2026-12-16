# 本プロジェクトのフォーマット解析および変換仕様の実装は、**MCC Tool Chest のデコンパイル結果**を参考にして構築されています。
# ReMCC

Minecraft Java Edition（1.12.2）のワールドデータを、Minecraft: Wii U Edition（Legacy Console Edition）向けセーブデータ形式へ変換する C++20 ツールです。

MCC Tool Chest のワールド変換時に原因不明のクラッシュ／フリーズが多発したため再実装しており、調査の結果、**本家 MCC Tool Chest の `SparseDataStorage`（ブロックデータ値領域）エンコードにおいて、光源（`SparseLightStorage`）専用の全 `0xFF` 省略コード `0x81` を誤って出力してしまうバグ**が原因であると特定しました（1 チャンクの水平 1 層 16×16 がすべてデータ値 `15` のブロック—黒の羊毛や黒の堅焼き粘土など—で埋まると発生し、実機側で範囲外リードおよびヒープバッファオーバーフローを引き起こします。詳細は [issue/stained_clay_freeze.md](issue/stained_clay_freeze.md) を参照）。ReMCC ではこの不具合を修正済みです。


## 主な機能

- **GUI (`remcc_gui.exe`) / CLI (`remcc_cli.exe`)**
  - Java Edition ワールドフォルダの自動検出・選択（アイコン／ワールド名表示対応）
  - ブロック置換・バイオーム置換ルール（コンボボックス検索・デフォルト置換リセット対応）
  - ディメンション別変換選択（Overworld / Nether / The End）
  - エンティティ／ブロックエンティティ変換の ON/OFF 切り替え
  - マルチスレッドによるリージョン／チャンク並列変換
  - Wii U セーブコンテナ（`CompressWII` + Zlib）および `.ext` メタデータファイルの生成
  - ワールド設定タブによるゲームモード・難易度・ホストオプション（`4J_HOSTOPTIONS`）・ゲームルールの編集

## ディレクトリ構成

- `src/WorldConverter.Core` — バイナリ I/O、RLE、Zlib/GZip 圧縮・展開
- `src/WorldConverter.NBT` — Big-Endian NBT パーサ／ライタ
- `src/WorldConverter.BlockMapping` — ブロック／バイオーム置換ルール
- `src/WorldConverter.Java` — Java Edition Anvil / `.mca` / `level.dat` 読み込み
- `src/WorldConverter.LegacyConsole` — TU17 チャンク変換、`ConsoleRegion`、`level.dat` 変換
- `src/WorldConverter.SaveFormat` — Wii U セーブコンテナおよび `.ext` 生成
- `src/WorldConverter.CLI` — CLI 実行ファイル (`remcc_cli.exe`)
- `src/WorldConverter.GUI` — wxWidgets GUI アプリケーション (`remcc_gui.exe`)
- `tests/WorldConverter.Tests` — 単体・E2E スモークテスト (`WorldConverter.ModuleSmokeTests`)
- `third_party/wxWidgets` — wxWidgets 3.2.6（Git サブモジュール）
- `issue/` — 解決済みの不具合記録と検証用ワールドデータ

## ビルド方法（Windows / MSVC / Ninja）

```powershell
# サブモジュールを含めて取得する場合
git submodule update --init --recursive

# 構成・ビルド
cmake -B build -G Ninja
cmake --build build

# テスト実行
ctest --test-dir build --output-on-failure
```

ビルド成果物は `build/Release/remcc_gui.exe` および `build/Release/remcc_cli.exe` に出力されます。

## 修正済みの主な不具合

- [issue/stained_clay_freeze.md](issue/stained_clay_freeze.md) — 黒色の堅焼き粘土（`159:15`）や黒羊毛（`35:15`）などデータ値 `15` が 1 層全面に並んだチャンクでフリーズ／クラッシュする問題（`SparseDataStorage` への `0x81` 混入を修正済み）
