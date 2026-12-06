# SD-Blast

トラックにパンチ・倍音・音圧を瞬時に与える、Windows 64-bit 対応の VST3 マルチエフェクトプラグインです。  
**サチュレーション／ハードクリップ＋レゾナント LPF＋1ノブコンプレッサー**を核に、ワンノブの **Macro** 操作と詳細エディット、さらに現代の制作環境で扱いやすい **Sub Protect / Low Mono / Auto-Gain / Oversampling / Safety Ceiling** を備えています。

> [!NOTE]
> トラック単体・グループバス向けの設計です。マスターバスでのマルチバンド・マキシマイズは別プラグイン（SD-Maxi 等）と併用する前提で設計されています。

- **フォーマット**: VST3 (64-bit)
- **対応 OS**: Windows 10 / Windows 11 (x64)
- **フレームワーク**: JUCE 8 (C++20)
- **バージョン**: 0.1.0
- **ライセンス**: GNU General Public License v3.0 (GPLv3)

---

## 主な特徴

- **4 キャラクター × Macro の即戦力操作**  
  `Warm` / `Punch` / `Bright` / `Hard` のキャラクターを選び、`MACRO` ノブを回すだけで `WARM`・`HARD`・`COMP` が連動します。後から個別ノブを触ればその項目だけリンクが外れて微調整でき、もう一度 `MACRO` や `CHARACTER` を動かせば再連動します。
- **滑らかに混ざる 2 系統の歪み**  
  偶数次倍音中心で太さを出す **WARM**（非対称 tanh サチュレーション）と、アグレッシブにエッジを立てる **HARD**（非対称ハードクリップ）を並列ブレンドします。0% 付近の繋ぎ目も滑らかで、小さな入力信号でもしっかり歪みます。
- **低域を守る Sub Protect & Low Mono**  
  `SUB` を有効にすると、`SUB BYPASS`（40〜200 Hz）以下の帯域は `Hard` クリップ・LPF・コンプレッサーをバイパスし、低域の輪郭を保ったまま中高域だけを派手に加工できます（`Warm` が掛かっている場合は低域にも 50% の温かみを付与）。`MONO` で 140 Hz 以下をモノラル化できます。
- **Auto-Gain と -0.2 dB Safety Ceiling**  
  入出力の RMS 音量差を自動補正する `AG`（±12 dB）と、ピーク超過を防ぐ `-0.2 dB` 安全シーリングにより、音量差に惑わされずに質感だけを比較・調整できます。
- **位相ズレのない内部パラレルミックス & オーバーサンプリング**  
  `1x / 2x / 4x` のオーバーサンプリング（既定 `2x`）は Wet 経路のみを処理し、Dry 経路を整数レイテンシ分（`2x` で 4 サンプル、`4x` で 6 サンプル）正確に遅延補正してミックスするため、中間 Mix 値や Mix 0% でも位相干渉が起きません。
- **リアルタイムビジュアライザ & 4 テーマ UI**  
  IN/OUT ピークとゲインリダクション（GR）の推移を描くスコープ、A/B 比較、対象限定 Randomize（`RND`）、`LIGHT/DARK × ORG/CYN` の 4 テーマを搭載しています。

---

## インストール（Windows）

1. ビルド済みの `SD-Blast.vst3` フォルダを以下へコピーします。
   ```text
   C:\Program Files\Common Files\VST3\SD-Blast.vst3
   ```
2. DAW（REAPER 等）を起動し、VST3 プラグインの再スキャンを実行します。

---

## 使い方と操作ガイド

### 基本的な音作りの流れ
1. **プリセットまたは Character を選ぶ**: まずは `Warm / Punch / Bright / Hard` や上部プリセットを選びます。
2. **MACRO で大枠を作る**: 25〜40% で自然な厚み、70% 以上で激しいサチュレーション／コンプ感が得られます。
3. **個別ノブで追い込む**: `WARM`・`HARD`・`COMP` を個別に触ると、右下の `L:` 表示からその文字（`W`/`H`/`C`）が消えて独立調整になります。
4. **低域とピークを整える**: キックやベースで低域を濁らせたくない場合は `SUB`（既定 90 Hz）や `MONO` を On にします。トランジェントを強く残したいドラムトラックでは `AG`（Auto-Gain）を Off にして `MIX` と `OUTPUT` で整えるのも効果的です。

### UI 操作・ショートカット
| 操作 | 動作 |
| :--- | :--- |
| 上下 / 左右ドラッグ・ホイール | パラメータ値の変更 |
| ダブルクリック | パラメータを既定値にリセット |
| `Alt` + クリック / `Shift` + ダブルクリック | 数値をキーボードから直接入力 |
| `A` / `B` | 2 つの設定スナップショットを保存・瞬時に比較 |
| `RND` | `WARM` / `HARD` / `LPF CUTOFF` / `COMP` のみをランダム化（入出力や保護設定は維持） |
| `LIGHT` / `DARK`, `ORG` / `CYN` | 4 種類のカラーテーマを切り替え |
| 右下コーナーをドラッグ | 比率固定でウィンドウサイズ変更（`540×420` 〜 `1440×1120`） |

---

## パラメータ一覧

| パラメータ | 範囲 / 選択肢 | 既定値 | 説明 |
| :--- | :--- | :--- | :--- |
| **Character** | Warm / Punch / Bright / Hard | Warm | Macro 目標値とキャラクター別トーンカーブを選択 |
| **Macro** | 0.0 〜 100.0 % | 30.0 % | `WARM` / `HARD` / `COMP` と内部プリドライブを一括制御 |
| **Input Drive** | -24.0 〜 +24.0 dB | 0.0 dB | Wet 経路への入力ゲイン |
| **Warm** | 0.0 〜 100.0 % | 15.0 % | 偶数次倍音中心のソフトサチュレーション量 |
| **Hard** | 0.0 〜 100.0 % | 0.0 % | 非対称ハードクリッピング量 |
| **LPF Cutoff** | 20 Hz 〜 20 kHz | 20 kHz | 歪み後のローパスフィルタ遮断周波数 |
| **LPF Res** | 0.0 〜 100.0 % | 0.0 % | LPF のレゾナンス（Q 値） |
| **Comp** | 0.0 〜 100.0 % | 25.0 % | 1ノブコンプレッサーの掛かり具合（レシオ・スレッショルド・アタック連動） |
| **Thick** | Off / On | Off | コンプのレシオ 1.5 倍・スレッショルド -6 dB・リリース 250 ms 化 |
| **Sub Protect** | Off / On | On | `Sub Bypass` 以下の低域を歪み・LPF・コンプから保護 |
| **Sub Bypass** | 40 〜 200 Hz | 90 Hz | `Sub Protect` のクロスオーバー周波数 |
| **Low Mono** | Off / On | Off | 140 Hz 以下の低域をモノラル化 |
| **Oversampling** | 1x / 2x / 4x | 2x | Wet 経路のオーバーサンプリング倍率 |
| **Auto-Gain** | Off / On | On | 入出力の RMS 音量差を自動補正（±12 dB） |
| **Safety Ceiling** | Off / -0.2 dB | -0.2 dB | Wet 出力のピーク上限を -0.2 dBFS に制限 |
| **Mix** | 0.0 〜 100.0 % | 100.0 % | 原音（Dry）と加工音（Wet）のブレンド比率 |
| **Output** | -24.0 〜 +12.0 dB | 0.0 dB | 最終出力トリム |
| **Bypass** | Off / On | Off | レイテンシ整合付きハードバイパス |

---

## プリセット一覧

| プリセット名 | Character | Macro | Warm | Hard | Comp | LPF Cutoff | Sub Protect | Mix |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| **Default** | Warm | 30% | 25% | 0% | 25% | 20 kHz | On (90 Hz) | 100% |
| **Warm Glue** | Warm | 35% | 25% | 0% | 30% | 20 kHz | On (90 Hz) | 100% |
| **Drum Punch** | Punch | 40% | 20% | 10% | 40% | 18 kHz | On (90 Hz) | 100% |
| **Bass Hard** | Hard | 35% | 20% | 30% | 35% | 12 kHz | On (90 Hz) | 80% |
| **Pluck Bright** | Bright | 30% | 10% | 15% | 25% | 20 kHz | On (120 Hz) | 100% |
| **Gabber Kick** | Hard | 70% | 50% | 65% | 60% | 12 kHz | Off | 100% |

---

## ビルドとテスト

### 必要環境
- CMake 3.22 以上
- Visual Studio 2022（C++ デスクトップ開発ワークロード）または C++20 対応コンパイラ
- JUCE 8.0.6（CMake `FetchContent` で自動取得。ローカルに JUCE がある場合は `-DFETCHCONTENT_SOURCE_DIR_JUCE=<path>` で再利用可能）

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

### テストスイート
- **BlastEngineTest**: DSP コアの単体テスト（JUCE 非依存）11 項目（Macro 目標値、歪み連続性・小入力ハードクリップ、キャラクター別トーン、コンプ連動、低域保護、Low Mono、Safety Ceiling、Auto-Gain、非有限値入力ガード等）。
- **ProcessorTest**: プロセッサ・エディタの統合テスト 14 項目（1x/2x/4x ヌルテスト、Safety Ceiling、Auto-Gain、Macro 連動、プリセット、バイパス時の遅延整合、大ブロック長分割、状態保存/復元、エディタレイアウトと開いた状態での復元等）。

---

## ライセンス

[GNU General Public License v3.0](LICENSE)
