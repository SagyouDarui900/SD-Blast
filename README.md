# SD-Blast

[日本語](README.md) | [English](README.en.md)

サチュレーション、ハードクリッピング、レゾナントローパスフィルタ、および 1 ノブ・コンプレッサーを備えた 64-bit VST3 エフェクトプラグインです。トラック単体およびグループバスでの使用を対象としています（マルチバンド・マキシマイズ処理は含まず、別プラグインとの直列使用を前提としています）。

- **フォーマット**: VST3 (64-bit)
- **対応 OS**: Windows 10 / Windows 11 (x64)
- **フレームワーク**: JUCE 8 (C++20)
- **バージョン**: 0.2.1
- **ライセンス**: GNU General Public License v3.0 (GPLv3)

## 主な機能

- **7 種類のキャラクターと Macro 連動**
  - `Warm` / `Punch` / `Bright` / `Hard` / `Bitcrush` / `Rectify` / `Wavefold` のキャラクターを選択して `MACRO` ノブを操作すると、`WARM`・`HARD`・`COMP` の各パラメータがキャラクターごとの目標値へ向かって連動します。
  - 個別ノブを直接操作すると該当項目のみ連動が解除され、`MACRO` または `CHARACTER` を再操作すると再び連動します。
  - `Bitcrush` はビット深度をドライブで下げる量子化歪み、`Rectify` は全波整流、`Wavefold` は三角波フォールドです。3 種の Macro 目標値は暫定のため、聴感での確認が必要です。
- **並列 2 系統の歪み処理**
  - 非対称 tanh サチュレーション（`WARM`）と、ドライブ連動ゲイン付きの非対称ハードクリップ（`HARD`）を並列で混合します。
  - 合算ドライブ量が `100%` 以下の範囲ではドライ信号と加算的にブレンドされ、`100%` を超える場合は比率で正規化されます。
- **Sub Protect と Low Mono**
  - `SUB` を有効にすると、`SUB BYPASS`（`40〜200 Hz`）以下の帯域を Linkwitz-Riley 2 次クロスオーバーで分割し、`HARD` クリップ・LPF・コンプレッサーをバイパスします。低域側の `WARM` サチュレーション量は `SubW` で `Off` / `50%` を切り替えます（`WARM` が `0%` より大きい場合のみ有効、初期値 `50%`）。
  - `MONO` を有効にすると `140 Hz` 以下の低域をモノラル化します。
- **Auto-Gain と Safety Ceiling**
  - `AG`（Auto-Gain）は入力とリミッター後出力の RMS 差（`400 ms` 窓、`100 ms` 平滑化、変化速度上限 `12 dB/秒`）を `±12 dB` の範囲で補正します。
  - `Ceil -0.2` は最終段の出力ピークを `-0.2 dBFS` に制限します。`Output` トリムの後段にあるため、`Output +12 dB` と組み合わせても出力は `-0.2 dBFS` を超えません。
- **オーバーサンプリングと Dry 遅延整合**
  - 歪み・LPF 段に `1x / 2x / 4x / 8x`（初期値 `2x`）のオーバーサンプリングを適用します。コンプレッサー／リミッターは基本レートで動作します。
  - Dry 経路は Wet の整数レイテンシ（`1x`: 0 サンプル、`2x`: 4 サンプル、`4x`: 6 サンプル、`8x`: 6 サンプル）分だけ遅延線を通して基本レートで混合するため、Mix `0%` では入力と出力がサンプル単位で一致します。なお歪み・LPF 段のフィルタは最小位相 IIR で、周波数ごとの位相応答は平坦ではありません。時間整合（レイテンシ）と位相応答は別の性質です。
- **ビジュアライザと固定 Light / Orange パレット**
  - 入出力トランスファー曲線（`SHAPER`）、周波数応答曲線（`TONE / LPF`）、および `IN` / `OUT` / `GR` メーターを表示します。
  - 描画パスはパラメータ変更時にのみ再生成し、無音かつパラメータ無変化の状態では再描画を行いません。配色は Light / Orange 固定パレットで、テーマ切替はありません。組み込みフォントは `Audiowide` と `Share Tech Mono` です。
- **A/B スロット比較**
  - ビジュアライザ上部の `A` / `B` ボタンで、2 つの設定スナップショットを切り替えて比較します。スナップショットはプロセッサ側で保持され、切り替えはホストへのオートメーション通知を行いません。A/B スロットと選択中のスロットはプロジェクト保存データに含まれ、再読み込み後も保持されます。

## 用語説明

- **サチュレーション (Saturation)**: 入力信号が大きくなるにつれて緩やかに波形を丸め、倍音成分を付加する非線形処理です。
- **ハードクリッピング (Hard Clipping)**: 一定の閾値を超えた信号の振幅を強制的に制限し、鋭い倍音とピーク抑制を行う処理です。
- **Linkwitz-Riley クロスオーバー**: 入力信号を低域と高域に分割する際、再合成時の振幅応答が平坦になるように設計されたフィルタ構成です。
- **オーバーサンプリング (Oversampling)**: 内部のサンプリング周波数を一時的に高めて非線形処理（歪みなど）を行い、折り返し雑音（エイリアシング）の発生を抑える手法です。
- **Auto-Gain**: 処理前後の実効音量（RMS）を比較し、音量変化を自動的に相殺して聴感上の比較を容易にする機能です。

## 操作方法

1. 上部のプリセットメニューまたは `Character` セレクタで基本特性を選択します。
2. `MACRO` ノブで全体の加工量を調整します。連動中のノブには `[M]` が表示されます。
3. 個別の `WARM`・`HARD`・`COMP` ノブを操作すると連動が解除され、ノブの `[M]` 表示および右下の `LINK` 表示から該当項目が外れます。
4. 低域の歪みやステレオ広がりを抑える場合は `SUB` および `MONO` を有効にします。

### 画面操作

| 操作 | 動作 |
| :--- | :--- |
| ドラッグ・マウスホイール | パラメータ値の変更 |
| `Shift` + ドラッグ | パラメータ値の微調整（感度 0.133 倍、フルレンジ 1800 px） |
| ダブルクリック | パラメータを初期値へ戻す |
| `Alt` + クリック / `Shift` + ダブルクリック | 数値のキーボード入力 |
| `A` / `B` ボタン | 2 つの設定スナップショットを切り替えて比較（ホストへのオートメーション通知なし） |
| `RND` ボタン | `WARM` / `HARD` / `LPF CUTOFF` / `COMP` の値をランダムに変更 |
| ウィンドウ右下隅のドラッグ | アスペクト比（`720:500`）を保持したリサイズ（`540×375` 〜 `1440×1000`） |

## パラメータ一覧

すべてのパラメータは DAW のオートメーションおよびプロジェクト保存に対応しています。

| パラメータ ID | 表示名 | 範囲 / 選択肢 | 初期値 | 説明 |
| :--- | :--- | :--- | :--- | :--- |
| `character` | Character | `Warm` / `Punch` / `Bright` / `Hard` / `Bitcrush` / `Rectify` / `Wavefold` | `Warm` | Macro 目標値、トーンシェルフ、コンプおよび歪み特性の切り替え |
| `macro` | Macro | `0.0 〜 100.0 %` | `30.0 %` | 連動中の `WARM`・`HARD`・`COMP` およびプリドライブの制御 |
| `input_drive` | Input Drive | `-24.0 〜 +24.0 dB` | `0.0 dB` | Wet 経路の入力ゲイン |
| `warm_drive` | Warm | `0.0 〜 100.0 %` | `25.0 %` | ソフトサチュレーション量 |
| `hard_drive` | Hard | `0.0 〜 100.0 %` | `0.0 %` | 非対称ハードクリッピング量（`Bitcrush` / `Rectify` / `Wavefold` では各歪み量） |
| `lpf_cutoff` | LPF Cutoff | `20 Hz 〜 20 kHz` | `20 kHz` | ローパスフィルタの遮断周波数 |
| `lpf_res` | LPF Res | `0.0 〜 100.0 %` | `0.0 %` | ローパスフィルタのレゾナンス（Q 値） |
| `comp_amount` | Comp | `0.0 〜 100.0 %` | `25.0 %` | レシオ・スレッショルド・アタックを一括制御するコンプレッサー量 |
| `thick` | Thick | `Off` / `On` | `Off` | コンプのレシオ 1.5 倍、スレッショルド -6 dB、リリース 250 ms 化、および飽和処理の追加 |
| `sub_protect` | Sub Protect | `Off` / `On` | `On` | `Sub Bypass` 以下の帯域を歪み・LPF・コンプからバイパス |
| `sub_bypass` | Sub Bypass | `40 〜 200 Hz` | `90 Hz` | `Sub Protect` の分割周波数 |
| `sub_warm` | Sub Warm | `Off` / `50%` | `50%` | 保護した低域への `WARM` サチュレーション量（`0%` で低域は素通し）。プリセットでは変更されません |
| `low_mono` | Low Mono | `Off` / `On` | `Off` | 140 Hz 以下のモノラル化 |
| `oversampling` | Oversampling | `1x` / `2x` / `4x` / `8x` | `2x` | 歪み・LPF 段のオーバーサンプリング倍率 |
| `auto_gain` | Auto-Gain | `Off` / `On` | `On` | 入出力 RMS 差に基づく自動ゲイン補正（`±12 dB`） |
| `safety_ceiling` | Safety Ceiling | `Off` / `-0.2 dB` | `-0.2 dB` | 最終出力（`Output` トリム後）のピーク上限設定 |
| `mix` | Mix | `0.0 〜 100.0 %` | `100.0 %` | Dry 信号と Wet 信号の混合比率 |
| `output` | Output | `-24.0 〜 +12.0 dB` | `0.0 dB` | 最終出力トリム |
| `bypass` | Bypass | `Off` / `On` | `Off` | レイテンシ補償を維持したバイパス |

## プリセット一覧

| # | プリセット名 | Character | 主要設定概要 |
| :---: | :--- | :---: | :--- |
| 1 | `Default` | `Warm` | Macro 30%, Warm 25%, Hard 0%, Comp 25%, Sub Protect On (90 Hz), Mix 100% |
| 2 | `Warm Glue` | `Warm` | Macro 35%, Warm 25%, Hard 0%, Comp 30%, Sub Protect On (90 Hz), Mix 100% |
| 3 | `Drum Punch` | `Punch` | Macro 40%, Warm 20%, Hard 10%, Comp 40%, LPF 18 kHz, Sub Protect On (90 Hz) |
| 4 | `Bass Hard` | `Hard` | Macro 35%, Warm 20%, Hard 30%, Comp 35%, LPF 12 kHz, Mix 80% |
| 5 | `Pluck Bright` | `Bright` | Macro 30%, Warm 10%, Hard 15%, Comp 25%, Sub Protect On (120 Hz) |
| 6 | `Gabber Kick` | `Hard` | Macro 90%, Warm 85%, Hard 95%, Comp 75%, In +14 dB, Thick On, AG Off, Sub Off |
| 7 | `Drum Smash` | `Punch` | Macro 65%, Warm 25%, Hard 20%, Comp 75%, Thick On, AG Off, Mix 45% |
| 8 | `Snare Snap` | `Punch` | Macro 50%, Warm 15%, Hard 25%, Comp 55%, LPF 18 kHz, Sub Protect On (110 Hz) |
| 9 | `808 Sub Safe` | `Warm` | Macro 45%, Warm 45%, Hard 10%, Comp 30%, LPF 10 kHz, Low Mono On, Sub 100 Hz |
| 10 | `Acid Reso` | `Hard` | Macro 60%, Warm 25%, Hard 55%, Comp 40%, LPF 3.2 kHz (Res 55%) |
| 11 | `Vocal Grit` | `Bright` | Macro 35%, Warm 20%, Hard 10%, Comp 35%, Sub Protect On (120 Hz), Mix 75% |
| 12 | `Lo-Fi Crush` | `Hard` | Macro 55%, Warm 30%, Hard 50%, Comp 50%, LPF 4.5 kHz (Res 25%), Thick On, Sub Off |

## インストールとビルド

### インストール

#### インストーラー版（推奨）

1. GitHub の Releases ページから `SD-Blast-v0.2.1-win64-setup.exe` をダウンロードして実行します。
2. インストーラーが `SD-Blast.vst3` を次のディレクトリに配置します。
   ```text
   C:\Program Files\Common Files\VST3\SD-Audio\SD-Blast.vst3
   ```
   Windows SmartScreen の警告が表示された場合は、「詳細情報」を選択してから「実行」を選択します。
3. DAW を起動し、VST3 プラグインの再スキャンを実行します。

#### ZIP 版（手動配置）

1. GitHub の Releases ページから `SD-Blast-v0.2.1-win64-vst3.zip` をダウンロードします。
2. zip を展開し、`SD-Blast.vst3` フォルダを次のディレクトリに配置します。
   ```text
   C:\Program Files\Common Files\VST3\SD-Blast.vst3
   ```
   `SD-Audio` サブフォルダ（`C:\Program Files\Common Files\VST3\SD-Audio\SD-Blast.vst3`）へ配置してもかまいません。
3. DAW を起動し、VST3 プラグインの再スキャンを実行します。

### ビルド手順

必要環境: CMake 3.22 以上、Visual Studio 2022（C++ デスクトップ開発ワークロード）または C++20 対応コンパイラ（JUCE 8.0.6 は CMake `FetchContent` で取得）

#### Windows (Visual Studio 2022)

```powershell
cmake -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
```

#### Linux

```sh
cmake -B build
cmake --build build -j4
```

### テスト

```powershell
ctest --test-dir build -C Release --output-on-failure
```

- `BlastEngineTest`: DSP コア単体テスト（JUCE 非依存、20 項目）
- `ProcessorTest`: プロセッサおよびエディタ統合テスト（21 項目）

## 仕様上の補足

### ディレクトリ構成

```text
SD-Blast/
├── .github/
│   └── workflows/
│       └── build.yml        # Windows / Linux ビルド・テスト、ASan・UBSan、pluginval、Release 添付
├── CMakeLists.txt
├── installer/
│   └── SD-Blast.iss         # Windows インストーラー (Inno Setup)
├── LICENSE
├── README.md                # 日本語
├── README.en.md             # 英語
├── Resources/
│   └── Fonts/               # Audiowide, Share Tech Mono (SIL OFL 1.1)
├── Source/
│   ├── BlastEngine.h        # DSP コア
│   ├── PluginEditor.*       # GUI エディタ
│   ├── PluginProcessor.*    # オーディオプロセッサ・APVTS
│   ├── StrictParse.h        # ロケール非依存の厳密な数値パース
│   └── ui/
│       ├── BlastVisualizer.h
│       ├── RetroLookAndFeel.h
│       └── SDCommonUI.h
└── Tests/
    ├── BlastEngineTest.cpp
    └── ProcessorTest.cpp
```

## 注意事項

- v0.2.0 で Safety Ceiling が `Output` トリムの後段へ移動しました。既存のプロジェクトで `Output` が 0 より大きく、かつ Ceiling が有効なものは、出力の頭が小さくなります。
- v0.2.0 でオーバーサンプリングの適用範囲を分離しました（歪み・LPF 段だけが OS レート）。2x ではピークが約 −4.9%、4x では約 −7.6% 変わります。
- 本プラグインは生成 AI のサポートを受けて作成されました。個別の環境依存の不具合や機能追加要望には対応できない場合があります。不具合修正等のプルリクエストは受け付けています。
- 本ソフトウェアの使用によって生じた損害や障害について、作成者は責任を負いません。

## ライセンス

- **本体ソースコード**: [GNU General Public License v3.0](https://www.gnu.org/licenses/gpl-3.0.html)（Copyright (c) 2026 🈂️行、`LICENSE` を参照）
- **組み込みフォント** (`Audiowide`, `Share Tech Mono`): SIL Open Font License 1.1（`Resources/Fonts/Audiowide-OFL.txt`, `Resources/Fonts/ShareTechMono-OFL.txt`）
- **JUCE 8**: [JUCE ライセンス条項](https://juce.com/juce-8-licence/)に準拠します。JUCE 8 は AGPLv3 または商用ライセンスで提供されており、JUCE 8 をリンクした本プラグインのバイナリ（VST3）には AGPLv3 の条件が適用されます。バイナリの再配布時は AGPLv3 の条件（対応するソースコードの提供を含む）を満たす必要があります。なお、この記載はライセンス条文の整理であり、法的助言ではありません。
