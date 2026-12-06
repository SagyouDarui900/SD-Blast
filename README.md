# SD-Blast

サチュレーション、ハードクリップ、レゾナントローパスフィルタ、1ノブコンプレッサーを備えた Windows 64-bit 用 VST3 エフェクトプラグインです。トラック単体およびグループバスでの使用を対象としています。マルチバンド・マキシマイズ処理は別プラグインとの直列使用を前提としており、本プラグインには含まれていません。

- **フォーマット**: VST3 (64-bit)
- **対応 OS**: Windows 10 / Windows 11 (x64)
- **フレームワーク**: JUCE 8 (C++20)
- **バージョン**: 0.1.0
- **ライセンス**: GNU General Public License v3.0 (GPLv3)

---

## 主な機能

- **4 キャラクターと Macro 連動**:
  `Warm` / `Punch` / `Bright` / `Hard` のキャラクターを選択し、`MACRO` ノブを操作すると、`WARM`・`HARD`・`COMP` の各パラメータがキャラクターごとの目標値へ向かって連動します。各ノブを個別に操作するとその項目のみ連動が解除され、`MACRO` または `CHARACTER` を再び操作すると再連動します。
- **2 系統の歪み処理**:
  非対称 tanh サチュレーション（`WARM`）と、ドライブ連動ゲイン付きの非対称ハードクリップ（`HARD`）を並列でブレンドします。合算ドライブ量が 100% 以下の範囲ではドライ信号と加算的にブレンドされ、100% を超える場合は比率で正規化されます。
- **Sub Protect と Low Mono**:
  `SUB` を有効にすると、`SUB BYPASS`（40〜200 Hz）で指定した周波数以下を Linkwitz-Riley 2 次クロスオーバーで分割し、`HARD` クリップ・LPF・コンプレッサーをバイパスします（`WARM` が 0% より大きい場合、低域側には 50% のサチュレーションを適用します）。`MONO` を有効にすると 140 Hz 以下をモノラル化します。
- **Auto-Gain と Safety Ceiling**:
  `AG`（Auto-Gain）は入力とリミッター後出力の RMS 差（400 ms 窓、100 ms 平滑化、変化速度上限 12 dB/秒）を ±12 dB の範囲で補正します。`Ceil -0.2` は Wet 経路の出力ピークを -0.2 dBFS に制限します。
- **オーバーサンプリングと位相整合 Dry/Wet ミックス**:
  `1x / 2x / 4x`（既定 `2x`）のオーバーサンプリングは Wet 経路のみに適用します。Dry 経路は整数レイテンシ（`1x`: 0 サンプル、`2x`: 4 サンプル、`4x`: 6 サンプル）分だけ遅延線を通して基本レートでミックスするため、中間 Mix 値および Mix 0% で位相ずれが発生しません。
- **ビジュアライザと 4 テーマ UI**:
  左ペインに入出力トランスファー曲線（`SHAPER`）、右ペインに周波数応答曲線（`TONE / LPF`）および `IN` / `OUT` / `GR` メーターを表示します。描画パスはパラメータ変更時にのみ再生成し、無音かつパラメータ無変化の状態では再描画を行いません。カラーテーマは `LIGHT / DARK` と `ORG / CYN` の 4 種類を切り替えられます。

---

## インストール（Windows）

1. ビルド済みの `SD-Blast.vst3` フォルダを次のディレクトリにコピーします。
   ```text
   C:\Program Files\Common Files\VST3\SD-Blast.vst3
   ```
2. DAW（REAPER 等）を起動し、VST3 プラグインの再スキャンを実行します。

---

## 操作方法

1. 上部のプリセットメニューまたは `Character` セレクタで基本設定を選びます。
2. `MACRO` ノブで全体の加工量を調整します。連動中のノブには `[M]` が表示されます。
3. 個別の `WARM`・`HARD`・`COMP` ノブを操作すると連動が解除され、ノブの `[M]` 表示および右下の `LINK` 表示から該当項目が外れます。
4. 低域の歪みやステレオ広がりを抑えたい場合は `SUB` および `MONO` を有効にします。

### UI 操作一覧

| 操作 | 動作 |
| :--- | :--- |
| ドラッグ・マウスホイール | パラメータ値の変更 |
| ダブルクリック | パラメータを既定値へ戻す |
| `Alt` + クリック / `Shift` + ダブルクリック | 数値のキーボード入力 |
| `A` / `B` | 2 つの設定スナップショットを切り替えて比較 |
| `RND` | `WARM` / `HARD` / `LPF CUTOFF` / `COMP` の値をランダムに変更 |
| `LIGHT` / `DARK`, `ORG` / `CYN` | カラーテーマの切り替え |
| 右下コーナーのドラッグ | アスペクト比を保ったリサイズ（`540×375` 〜 `1440×1000`） |

---

## パラメータ一覧

| パラメータ | 範囲 / 選択肢 | 既定値 | 内容 |
| :--- | :--- | :--- | :--- |
| **Character** | Warm / Punch / Bright / Hard | Warm | Macro 目標値、トーンシェルフ、コンプおよび歪み特性の切り替え |
| **Macro** | 0.0 〜 100.0 % | 30.0 % | 連動中の `WARM`・`HARD`・`COMP` およびプリドライブの制御 |
| **Input Drive** | -24.0 〜 +24.0 dB | 0.0 dB | Wet 経路の入力ゲイン |
| **Warm** | 0.0 〜 100.0 % | 15.0 % | ソフトサチュレーション量 |
| **Hard** | 0.0 〜 100.0 % | 0.0 % | 非対称ハードクリッピング量 |
| **LPF Cutoff** | 20 Hz 〜 20 kHz | 20 kHz | ローパスフィルタの遮断周波数 |
| **LPF Res** | 0.0 〜 100.0 % | 0.0 % | ローパスフィルタのレゾナンス（Q 値） |
| **Comp** | 0.0 〜 100.0 % | 25.0 % | レシオ・スレッショルド・アタックを一括制御するコンプレッサー量 |
| **Thick** | Off / On | Off | コンプのレシオ 1.5 倍、スレッショルド -6 dB、リリース 250 ms 化、および飽和処理の追加 |
| **Sub Protect** | Off / On | On | `Sub Bypass` 以下の帯域を歪み・LPF・コンプからバイパス |
| **Sub Bypass** | 40 〜 200 Hz | 90 Hz | `Sub Protect` の分割周波数 |
| **Low Mono** | Off / On | Off | 140 Hz 以下のモノラル化 |
| **Oversampling** | 1x / 2x / 4x | 2x | Wet 経路のオーバーサンプリング倍率 |
| **Auto-Gain** | Off / On | On | 入出力 RMS 差に基づく自動ゲイン補正（±12 dB） |
| **Safety Ceiling** | Off / -0.2 dB | -0.2 dB | Wet 出力のピーク上限設定 |
| **Mix** | 0.0 〜 100.0 % | 100.0 % | Dry 信号と Wet 信号の混合比率 |
| **Output** | -24.0 〜 +12.0 dB | 0.0 dB | 最終出力トリム |
| **Bypass** | Off / On | Off | レイテンシ補償を維持したバイパス |

---

## プリセット一覧

| プリセット名 | Character | Macro | Warm | Hard | Comp | LPF Cutoff | Sub Protect | Mix |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| **Default** | Warm | 30% | 25% | 0% | 25% | 20 kHz | On (90 Hz) | 100% |
| **Warm Glue** | Warm | 35% | 25% | 0% | 30% | 20 kHz | On (90 Hz) | 100% |
| **Drum Punch** | Punch | 40% | 20% | 10% | 40% | 18 kHz | On (90 Hz) | 100% |
| **Bass Hard** | Hard | 35% | 20% | 30% | 35% | 12 kHz | On (90 Hz) | 80% |
| **Pluck Bright** | Bright | 30% | 10% | 15% | 25% | 20 kHz | On (120 Hz) | 100% |
| **Gabber Kick** | Hard | 90% | 85% | 95% | 75% | 9.5 kHz (Res 20%, In +14 dB, Thick On, AG Off) | Off | 100% |
| **Drum Smash** | Punch | 65% | 25% | 20% | 75% | 16 kHz (Thick On, AG Off) | On (90 Hz) | 45% |
| **Snare Snap** | Punch | 50% | 15% | 25% | 55% | 18 kHz | On (110 Hz) | 100% |
| **808 Sub Safe** | Warm | 45% | 45% | 10% | 30% | 10 kHz (Low Mono On) | On (100 Hz) | 100% |
| **Acid Reso** | Hard | 60% | 25% | 55% | 40% | 3.2 kHz (Res 55%) | On (90 Hz) | 100% |
| **Vocal Grit** | Bright | 35% | 20% | 10% | 35% | 20 kHz | On (120 Hz) | 75% |
| **Lo-Fi Crush** | Hard | 55% | 30% | 50% | 50% | 4.5 kHz (Res 25%, Thick On) | Off | 100% |

---

## ビルドとテスト

### 必要環境
- CMake 3.22 以上
- Visual Studio 2022（C++ デスクトップ開発ワークロード）または C++20 対応コンパイラ
- JUCE 8.0.6（CMake `FetchContent` で取得。ローカルの JUCE を再利用する場合は `-DFETCHCONTENT_SOURCE_DIR_JUCE=<path>` を指定）

### Windows (Visual Studio 2022)
```bat
cmake -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

### Linux
```sh
cmake -B build
cmake --build build -j4
ctest --test-dir build --output-on-failure
```

### テスト構成
- **BlastEngineTest**: DSP コア単体テスト（JUCE 非依存、11 項目）。Macro 目標値、低ドライブ連続性、小振幅クリッピング、キャラクター別高域特性、コンプ連動、低域保護、Low Mono、安全シーリング、Auto-Gain 精度、非有限値ガードを検証します。
- **ProcessorTest**: プロセッサ・エディタ統合テスト（14 項目）。1x/2x/4x の Mix 0% ヌルテスト、バイパス時の遅延整合、大ブロック分割、状態保存/復元、エディタレイアウト境界と開いた状態での復元を検証します。

---

## ライセンス

[GNU General Public License v3.0](LICENSE)
