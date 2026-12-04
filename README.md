# SD-Blast

You Wa Shock! / CamelCrusher系の派手系トラック用エフェクトを、クリーンルームで新規実装した VST3 プラグイン (Windows 64-bit)。1本のトラックに挿して音を派手にし、存在感を上げる。マスターバス用のリミッターとマルチバンド・マキシマイザーは SD-Maxi の役割とし、このプラグインには入れていない。

- **対応形式**: VST3 (64-bit)
- **対応OS**: Windows 10 / Windows 11 (x64)
- **フレームワーク**: JUCE 8.0.6 (C++20)
- **バージョン**: 0.1.0
- **ライセンス**: GNU General Public License v3.0 (GPLv3)
- **公開**: ローカルだけ。GitHub へ push しない (2026-12-05、ユーザー決定)。

## クリーンルームについて

元の製品のコード、プリセットデータ、バイナリは使っていない。仕様は公開情報と聴感の設計目標から作った独自のものだ。A〜Dモード、Shock、Phat、Tube、Mech という名称は使わない。キャラクターは独自の Warm / Punch / Bright / Hard で、数値は仕様書の目標値から聴感で調整する出発点である。

## 信号フロー

入力ゲイン → 低域保護スプリット (Linkwitz-Riley 2次) → Warm / Hard (並列混合) → レゾナント LPF → 1ノブコンプレッサー (Thick) → 安全リミッター (-0.2 dBFS) → Auto-Gain (RMS) → Dry/Wet ミックス → 出力トリム

- **低域保護**: Sub Bypass 周波数より下は Warm / Hard とコンプレッサーを通さない。Low Mono が On の場合、140 Hz より下をモノラル化する。
- **Warm**: tanh 型ソフトサチュレーション。非対称成分を少量入れて偶数次倍音を中心にする。
- **Hard**: 非対称ハードクリップ。正側の制限は 1 - 0.7×Drive、負側はその 75%。
- **コンプレッサー**: Comp Amount でレシオ / スレッショルド / アタック / リリースを連動させる (0%: 1:1 / 0 dB / 10 ms、50%: 4:1 / -12 dB / 7 ms、100%: 8:1 / -24 dB / 5 ms、リリース 150 ms)。Thick が On の場合、レシオ 1.5 倍、スレッショルド -6 dB、リリース 250 ms。
- **Auto-Gain**: RMS 測定。測定窓 400 ms、平滑化 100 ms、補正 -12〜+12 dB、変化速度 12 dB/秒まで。測定点は入力 (処理前) と出力 (安全リミッターの後、Mix の前)。
- **オーバーサンプリング**: 1x / 2x / 4x、既定 2x。v0.1.0 では JUCE の Oversampling でエンジン全体をアップサンプリングする。仕様書の表では Warm / Hard / LPF だけが対象だが、エンジンを JUCE 非依存でテスト可能にするため、全体を上げる方式にした。時間ベースのパラメータ (アタック / リリース / RMS 窓) は実際のサンプルレートから換算されるため、ミリ秒単位の動作は仕様どおりになる。Dry と Wet は同じアップ / ダウンサンプリングを通るため、遅延補償は不要で、レイテンシはホストへ報告する (juce::dsp::DryWetMixer は使っていない)。
- **Macro**: Warm / Punch / Bright / Hard の目標値まで Warm / Hard / Comp を直線補間する。Macro 0% では 3 つとも 0。個別スライダーを動かすとその項目は連動から外れ、Macro を次に動かすと再び連動する。読み込み直後は連動なしで、プリセットの値がそのまま有効値になる。プリセット適用も連動なしになる。

## パラメータ一覧と既定値

| パラメータ | 範囲 | 既定値 |
| :--- | :--- | :--- |
| Character | Warm / Punch / Bright / Hard | Warm |
| Macro | 0〜100% | 30% |
| Input Drive | -24〜+24 dB | 0 dB |
| Sub Protect | Off / On | On |
| Sub Bypass | 40〜200 Hz | 90 Hz |
| Low Mono | Off / On | Off |
| Warm Drive | 0〜100% | 15% |
| Hard Drive | 0〜100% | 0% |
| LPF Cutoff | 20 Hz〜20 kHz | 20 kHz |
| LPF Res | 0〜100% | 0% |
| Comp Amount | 0〜100% | 25% |
| Thick | Off / On | Off |
| Oversampling | 1x / 2x / 4x | 2x |
| Auto-Gain | Off / On | On |
| Safety Ceiling | Off / -0.2 dB | -0.2 dB |
| Mix | 0〜100% | 100% |
| Output | -24〜+12 dB | 0 dB |
| Bypass | Off / On | Off |

Bypass は仕様書の 17 項目にはないが、SD-Maxi と同じく追加した。

## プリセット

| プリセット | Character | Macro | Warm | Hard | Comp | LPF Cutoff | Sub | Mix |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| Default | Warm | 30% | 15% | 0% | 25% | 20 kHz | On 90 Hz | 100% |
| Warm Glue | Warm | 35% | 25% | 0% | 30% | 20 kHz | On 90 Hz | 100% |
| Drum Punch | Punch | 40% | 20% | 10% | 40% | 18 kHz | On 90 Hz | 100% |
| Bass Hard | Hard | 35% | 20% | 30% | 35% | 12 kHz | On 90 Hz | 80% |
| Pluck Bright | Bright | 30% | 10% | 15% | 25% | 20 kHz | On 120 Hz | 100% |

## UI

SD-Duck と統一した見た目。テーマは LIGHT/DARK × ORG/CYN の 4 種。操作は SD-Duck と同じ水平バー型スライダー (ドラッグ、ダブルクリックで既定値、ホイール、右クリックで数値の直接入力)。サイズは 680×390 を基本とし、リサイズ可能 (上限 1360×780)。

上部にヘッダー (プラグイン名、プリセット、A/B 比較、ランダマイズ、バイパス、テーマ切替)、中央に入出力メーターと有効値 (Warm / Hard / Comp) と GR 表示、下部に Macro と各パラメータのバー型スライダーを並べる。単一画面で、Macro / Edit の切り替えはない。

- **A/B 比較**: A と B のボタンで、現在のパラメータ全体を保存し、もう一方のスナップショットと切り替える。
- **Randomize**: Warm / Hard / LPF Cutoff / Comp だけを変える。Character、Macro、Input、Sub、Mix、Output、Auto-Gain、Oversampling、安全シーリングは変えない。
- **メーター**: 入力ピーク、出力ピーク、ゲインリダクション (-40〜0 dB)。

## ビルド

### Windows (Visual Studio 2022)

```bat
cmake -B build -A x64
cmake --build build --config Release --target SD-Blast_VST3
```

VST3 は `C:\Program Files\Common Files\VST3\` に自動配置されるため、管理者権限で実行し、後で REAPER で再スキャンする。

### Linux (この VM、MinGW ではなく g++)

```sh
cmake -B build
cmake --build build -j2
ctest --test-dir build --output-on-failure
```

JUCE は FetchContent で取得する。SD-Duck のビルド済み JUCE が `~/workspace/_tmp/sd-plugins/sd-duck/build/_deps/juce-src` にある場合は、それを再利用する。

## テスト

- `BlastEngineTest` (JUCE 非依存、9件): Macro 目標値、コンプレッサー連動値 (Thick を含む)、無音、ヌルテスト (Mix 0% で残差 -90 dBFS 以下)、低域保護 (50 Hz、Hard 100%、On/Off の差)、Low Mono、 安全シーリング -0.2 dBFS、Auto-Gain 精度 (RMS 差 ±1.5 dB 以内)、非有限値入力ガード。
- `ProcessorTest` (JUCE コンソールアプリ、10件): ヌルテスト (1x と 2x)、安全シーリング (1x と 2x)、低域保護、Auto-Gain 精度、Macro の連動 / 解除 / 再連動、プリセット適用、バイパス、状態の保存/復元 (パラメータ + テーマ)、非有限値入力ガード。

```sh
ctest --test-dir build --output-on-failure
```

## 仕様との差分

- **オーバーサンプリングの対象**: 仕様書の表では Warm / Hard / LPF だけだが、v0.1.0 ではエンジン全体をアップサンプリングする (上記の理由)。
- **Dry/Wet ミックスの実装**: juce::dsp::DryWetMixer は使わず、エンジン内でミックスする。Dry と Wet が同じアップ / ダウンサンプリングを通るため、遅延補償は不要。
- **LPF / コンプレッサー / リミッターの実装**: 仕様書の JUCE クラス表 (StateVariableTPTFilter / Compressor / Limiter) の代わりに、エンジン内で std のみの同等処理 (RBJ ローパス、1ノブコンプレッサー、リミッターゲイン + ハードクランプ) を使った。JUCE 非依存でテストできるようにするため。
- **Bypass パラメータ**: 仕様書の 17 項目に加えて、SD-Maxi と同じ Bypass を追加した。
- **ヌルテスト (2x)**: Mix 0% でオーバーサンプリング 2x の場合、残差は -90 dBFS にはならない。理由は 2 つある。1 つは遅延で、ホストへ報告するレイテンシは 4 サンプルあり、テストではその分だけずらして比較する。もう 1 つは、ポリフェーズ IIR ハーフバンドフィルタの群遅延が整数ではなく約 4.5 サンプルのため、整数シフトでは位相誤差が残ることだ。実測値は、100 Hz で残差 0.00308 (-50.2 dBFS)、1 kHz で最良の整数シフトでも残差 0.031 (-30.2 dBFS) だった。テストの合格条件は 100 Hz で -46 dBFS 以下とした。1x では残差 0 (-90 dBFS 以下) になる。
- **既知の制限**: エディタを開いている最中にホスト側で状態を復元した場合、Macro のタイマー監視が再リンクすることがある。エディタを開く前に復元した場合は起きない。

## 未確認の点

- 画面と DAW (REAPER) での動作確認はしていない。
- pluginval はこの環境にないため、実行していない。
- CPU 負荷の測定はしていない。
- 音の聴感チューニング (Macro 目標値、プリセット値、歪みの係数) はしていない。仕様書の値は出発点である。
