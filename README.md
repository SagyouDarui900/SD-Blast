# SD-Blast

You Wa Shock! / CamelCrusher系の派手系トラック用エフェクトを、クリーンルームで新規実装した VST3 プラグイン (Windows 64-bit)。1本のトラックに挿して音を派手にし、存在感を上げる。マスターバス用のリミッターとマルチバンド・マキシマイザーは SD-Maxi の役割とし、このプラグインには入れていない。

- **対応形式**: VST3 (64-bit)
- **対応OS**: Windows 10 / Windows 11 (x64)
- **フレームワーク**: JUCE 8.0.6 (C++20)
- **バージョン**: 0.1.0
- **ライセンス**: GNU General Public License v3.0 (GPLv3)
- **公開**: GitHub (https://github.com/SagyouDarui900/SD-Blast)。ユーザーが 2026-12-05 に push した。

## クリーンルームについて

元の製品のコード、プリセットデータ、バイナリは使っていない。仕様は公開情報と聴感の設計目標から作った独自のものだ。A〜Dモード、Shock、Phat、Tube、Mech という名称は使わない。キャラクターは独自の Warm / Punch / Bright / Hard で、数値は仕様書の目標値から聴感で調整する出発点である。

## 信号フロー

入力で分岐し、Dry と Wet に分かれる。Dry は原音 (入力ゲイン適用前) を基本レートのまま通し、Wet の整数レイテンシ分だけ遅らせる。Wet は入力ゲイン → 低域保護スプリット (Linkwitz-Riley 2次) → Warm / Hard (並列混合) → レゾナント LPF → 1ノブコンプレッサー (Thick) → 安全リミッター (-0.2 dBFS) → Auto-Gain (RMS) の順に処理し、オーバーサンプリングするのは Wet 経路だけである。その後、Dry と Wet を基本レートでミックスし、出力トリムを掛ける。最終クランプは Wet 側にだけあり (エンジン内と、オーバーサンプリング時のミックス前)、ミックス後の信号には掛からないため、Dry の大きい信号や出力トリムのプラス分はシーリングを超えることがある。

- **低域保護**: Sub Bypass 周波数より下は Warm / Hard とコンプレッサーを通さない。Low Mono が On の場合、140 Hz より下をモノラル化する。
- **Warm**: tanh 型ソフトサチュレーション。非対称成分を少量入れて偶数次倍音を中心にする。
- **Hard**: 非対称ハードクリップ。正側の制限は 1 - 0.7×Drive、負側はその 75%。
- **コンプレッサー**: Comp Amount でレシオ / スレッショルド / アタック / リリースを連動させる (0%: 1:1 / 0 dB / 10 ms、50%: 4:1 / -12 dB / 7 ms、100%: 8:1 / -24 dB / 5 ms、リリース 150 ms)。Thick が On の場合、レシオ 1.5 倍、スレッショルド -6 dB、リリース 250 ms。
- **Auto-Gain**: RMS 測定。測定窓 400 ms、平滑化 100 ms、補正 -12〜+12 dB、変化速度 12 dB/秒まで。測定点は入力 (処理前) と出力 (安全リミッターの後、Mix の前)。
- **オーバーサンプリング**: 1x / 2x / 4x、既定 2x。Wet 経路だけを JUCE の Oversampling でアップサンプリングする。Dry は基本レートのまま通し、プロセッサ内の遅延線で Wet の整数レイテンシ分 (1x で 0 サンプル、2x で 4 サンプル、4x で 6 サンプル) だけ遅らせる。Oversampling は整数レイテンシを使う (useIntegerLatency = true、仕様書どおり) ため、Wet の分数群遅延は整数レイテンシに丸められ、Dry と Wet の位相は中間の Mix 値でも合う。コンストラクタの factor は指数で、2x は factor 1、4x は factor 2 である。時間ベースのパラメータ (アタック / リリース / RMS 窓) は実際のサンプルレートから換算されるため、ミリ秒単位の動作は仕様どおりになる。レイテンシはホストへ報告する (juce::dsp::DryWetMixer は使っていない)。Dry は入力ゲイン適用前の原音で、Mix 0% の出力は入力 × 出力トリムになる (出力トリム 0 dB で入力と同一)。Input Drive は Wet 側だけに掛かる。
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
| Default | Warm | 30% | 25% | 0% | 25% | 20 kHz | On 90 Hz | 100% |
| Warm Glue | Warm | 35% | 25% | 0% | 30% | 20 kHz | On 90 Hz | 100% |
| Drum Punch | Punch | 40% | 20% | 10% | 40% | 18 kHz | On 90 Hz | 100% |
| Bass Hard | Hard | 35% | 20% | 30% | 35% | 12 kHz | On 90 Hz | 80% |
| Pluck Bright | Bright | 30% | 10% | 15% | 25% | 20 kHz | On 120 Hz | 100% |
| Gabber Kick | Hard | 70% | 50% | 65% | 60% | 12 kHz | Off | 100% |

## UI

SD-Verb と統一した見た目。テーマは LIGHT/DARK × ORG/CYN の 4 種で、既定は LIGHT / ORG。操作は SD-Verb と同じロータリーノブ (ドラッグ、ダブルクリックで既定値、ホイール、Alt+クリックで数値の直接入力)。サイズは 720×560 を基本とし、縦横比を固定してリサイズ可能 (下限 540×420、上限 1440×1120)。

左サイドバー (タイトル、MACRO と CHARACTER の読み出し、ハニカム装飾、テーマ切替)、右上に波形ビジュアライザ (IN / OUT ピークと GR)、その下にオプション行 (Character / OS / Ceil / SUB / MONO / THICK / AG)、3 列のセクション (1. CRUSH、2. DYNAMICS、3. SUB & TONE) にノブを並べる。プリセット、A/B 比較、ランダマイズ、バイパスはビジュアライザ上部に置く。単一画面で、Macro / Edit の切り替えはない。

- **A/B 比較**: A と B のボタンで、現在のパラメータ全体を保存し、もう一方のスナップショットと切り替える。
- **Randomize**: Warm / Hard / LPF Cutoff / Comp だけを変える。Character、Macro、Input、Sub、Mix、Output、Auto-Gain、Oversampling、安全シーリングは変えない。
- **ビジュアライザ**: 波形 (入力ピークと出力ピーク) とゲインリダクション (-40〜0 dB) を表示する。サイドバーには MACRO と CHARACTER、DYNAMICS 列には GR と出力ピーク、SUB & TONE 列には実効値 (Warm / Hard / Comp) を表示する。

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
- `ProcessorTest` (JUCE コンソールアプリ、13件): ヌルテスト (Mix 0%、1x/2x/4x × 100 Hz/1 kHz/5 kHz の全 9 条件で残差 0、Mix 0% で入力ゲイン +6 dB の場合も Dry が変わらないことを確認)、安全シーリング (1x と 2x)、低域保護、Auto-Gain 精度、Macro の連動 / 解除 / 再連動、プリセット適用、バイパス、状態の保存/復元 (パラメータ + テーマ)、非有限値入力ガード、エディタのレイアウト (720×560 / 1440×1120) とエディタを開いたままの状態復元。

```sh
ctest --test-dir build --output-on-failure
```

## 仕様との差分

- **オーバーサンプリングの対象**: 仕様書どおり、Wet 経路だけをアップサンプリングする。Dry は基本レートのまま通す。2026-12-05 の設計変更で、当初の「エンジン全体をアップサンプリングする」方式から変えた。変更前は Dry もハーフバンドフィルタを通り、Mix 0% のヌルテストが 2x で -50.2 dBFS、1 kHz で -30.2 dBFS になっていた。
- **Dry/Wet ミックスの実装**: juce::dsp::DryWetMixer は使わず、プロセッサ内の遅延線で Dry を Wet の整数レイテンシ分だけ遅らせ、基本レートでミックスする。レイテンシはホストへ報告する (1x で 0 サンプル、2x で 4 サンプル、4x で 6 サンプル)。
- **LPF / コンプレッサー / リミッターの実装**: 仕様書の JUCE クラス表 (StateVariableTPTFilter / Compressor / Limiter) の代わりに、エンジン内で std のみの同等処理 (RBJ ローパス、1ノブコンプレッサー、リミッターゲイン + ハードクランプ) を使った。JUCE 非依存でテストできるようにするため。
- **Bypass パラメータ**: 仕様書の 17 項目に加えて、SD-Maxi と同じ Bypass を追加した。
- **Dry の定義**: Dry は入力ゲイン適用前の原音とする (仕様書の初版は「入力ゲイン適用後の原音」としていたが、2026-12-05 の統合でユーザー版の定義に変えた。理由は、ユーザー版がすでに GitHub に push され、Windows で確認された実装であり、JUCE の Oversampling の factor (指数) と整数レイテンシの扱いが正しいため。統合前の VM 側の実装は factor を 2 / 4 と直接指定しており、実際には 4x / 16x で動作し、エンジンのサンプルレートとも合っていなかったため採用しなかった)。Mix 0% の出力は入力 × 出力トリムになり、Input Drive は Wet 側だけに掛かる。
- **ヌルテスト**: Mix 0% の残差は 1x/2x/4x × 100 Hz/1 kHz/5 kHz の全 9 条件で 0 (-180 dBFS、測定下限) になり、仕様の -90 dBFS を満たす (2026-12-05、統合後の実測)。
- **最終クランプの位置**: 仕様書の信号フローはミックス後の最終クランプを想定しているが、実装ではクランプは Wet 側にだけある (エンジン内の Wet クランプと、オーバーサンプリング時のミックス前の Wet クランプ)。Dry の大きい信号と出力トリムのプラス分は、ミックス後にシーリングを超えることがある。Mix 100% の安全シーリングのテストは 1x と 2x で最大出力 0.977237 (-0.2 dBFS) を確認している。
- **エディタの状態復元**: エディタを開いている最中にホスト側で状態を復元した場合、Macro のタイマー監視が再リンクする問題は、stateRestoreCount で修正した。復元時は監視値を同期するだけで再リンクしない。エディタのレイアウト (720×560 / 1440×1120) と、エディタを開いたままの状態復元のテストがある。
- **エディタのSD-Verb式への作り直し (2026-12-05、ユーザー決定)**: 水平バー型スライダーのエディタ (680×390) を、SD-Verb式のエディタ (720×560、左サイドバー、ロータリーノブ、波形ビジュアライザ、既定テーマ LIGHT / ORG) に作り直した。DSPとパラメータは変えていない。

## 未確認の点

- 画面と DAW (REAPER) での動作確認はしていない。
- pluginval はこの環境にないため、実行していない。
- CPU 負荷の測定はしていない。
- 音の聴感チューニング (Macro 目標値、プリセット値、歪みの係数) はしていない。仕様書の値は出発点である。
