# DX12_VertexAnimation

DirectX 12 で **頂点アニメーション (Vertex Animation)** を行うサンプルプログラムです。

魚が泳ぐ動きを「キーフレームごとの全頂点の位置と法線」として **頂点アニメーションテクスチャ (VAT: Vertex Animation Texture)** にベイクし、頂点シェーダーで再生します。インスタンシングと組み合わせて、最大 8192 匹の魚を **1 回のドローコール** で描画します。

![スクリーンショット](docs/screenshot.png)

## 特徴

- **頂点アニメーションテクスチャ (VAT)**: 横 = 頂点番号、縦 = キーフレーム番号 の 2D テクスチャに、全頂点の位置と法線をフレームごとに格納
- **GPU で再生**: 頂点シェーダーが `SV_VertexID` とキーフレーム番号でテクスチャから位置・法線を読み出し、前後のキーフレームを線形補間
- **インスタンシング**: 魚ごとに再生位置と再生速度をずらし、群れ全体が同じポーズにならないようにしている。CPU は毎フレーム定数を 1 つ更新するだけ
- **依存ライブラリなし**: Windows SDK だけでビルドできます (`d3dx12.h` も使っていません)。魚のメッシュとアニメーションは起動時に CPU で手続き的に生成・ベイクするので、外部アセットも不要です
- **シェーダーはビルド時にコンパイル**: HLSL を DXC (シェーダーモデル 6.0) でコンパイルし、バイトコードを exe に埋め込み
- 4x MSAA、水中の背景とフォグ、Debug ビルドでの D3D12 デバッグレイヤー

## 動作環境

| 項目 | 内容 |
|---|---|
| OS | Windows 10 (1803 以降) / Windows 11 (64 ビット) |
| GPU | Direct3D 12 対応 (機能レベル 11.0 以上)。見つからない場合は WARP (ソフトウェア描画) で動作 |
| 開発環境 | **Visual Studio 2026** (ワークロード「C++ によるデスクトップ開発」: MSVC v145 ツールセット、Windows 11 SDK) |

## ビルドと実行

### Visual Studio 2026

1. `DX12_VertexAnimation.sln` を Visual Studio 2026 で開きます
2. ソリューション構成で `Debug` または `Release`、プラットフォームで `x64` を選びます
3. `F5` (デバッグ実行) または `Ctrl+F5` (デバッグなしで実行) を押します

### コマンドライン

「Developer PowerShell for VS 2026」で次を実行します。

```powershell
msbuild DX12_VertexAnimation.sln /p:Configuration=Release /p:Platform=x64
```

```powershell
.\bin\x64\Release\DX12_VertexAnimation.exe
```

- 実行ファイル: `bin\x64\<構成>\DX12_VertexAnimation.exe`
- 中間ファイル: `obj\x64\<構成>\DX12_VertexAnimation\` (コンパイル済みシェーダーのヘッダーは `CompiledShaders\` 内)

> **メモ**
> - Windows SDK は「インストールされている最新の Windows 10/11 SDK」を使う設定です (`WindowsTargetPlatformVersion` = `10.0`)。
> - Debug ビルドでは D3D12 デバッグレイヤーを有効にします。Windows のオプション機能「グラフィックス ツール」が入っていない場合は、デバッグレイヤーなしでそのまま動作します。
> - Visual Studio 2022 でビルドする場合は、プロジェクトのプロパティで「プラットフォーム ツールセット」を `v143` に変更してください。

## 操作方法

| 操作 | 内容 |
|---|---|
| マウス左ドラッグ | カメラの回転 |
| マウスホイール | ズーム |
| `Space` | 一時停止 / 再開 |
| `←` / `→` | 1 キーフレーム戻す / 進める (一時停止中のみ) |
| `↑` / `↓` | 再生速度を 2 倍 / 半分 (x1/16 〜 x8) |
| `I` | キーフレーム間の補間 ON / OFF |
| `W` | ワイヤーフレーム表示の切り替え |
| `+` / `-` | 魚の数を 2 倍 / 半分 (1 〜 8192 匹) |
| `V` | VSync ON / OFF |
| `R` | カメラを初期位置に戻す |
| `Esc` | 終了 |

ウィンドウのタイトルバーに、魚の数・FPS・再生中のキーフレーム・再生速度・各設定の状態が表示されます。

**試してみると分かりやすいこと**

- `↓` を 2 回押して再生速度を x0.25 にし、`I` で補間を OFF にすると、24 枚のキーフレームがパラパラ漫画のように切り替わる様子が見えます。補間を ON に戻すと滑らかになります。
- `W` でワイヤーフレームにすると、メッシュの形そのものが毎フレーム変形していることが分かります。

![ワイヤーフレーム表示](docs/wireframe.png)

## 仕組み

### 頂点アニメーションとは

ボーン (スケルトン) で頂点を動かすスケルタルアニメーションに対して、**頂点アニメーション** は「各キーフレームでの全頂点の位置」をそのまま記録しておき、再生時にそれを読み出す方式です。

- ボーンでは表現しにくい、布・液体・破壊・植物の揺れ・群集などの複雑な変形を、そのまま再生できる
- 再生時の計算は「2 フレーム分を読んで補間する」だけなので非常に軽い
- その代わり、データ量は「頂点数 × キーフレーム数」に比例して大きくなる

このデータをテクスチャに格納して頂点シェーダーから読むのが **VAT (Vertex Animation Texture)** で、Houdini などの DCC ツールでベイクしてゲームエンジンで再生する、という使い方が一般的です。このサンプルでは外部ファイルを使わないよう、同じ形式のデータを起動時に CPU で作っています。

### 全体の流れ

```text
[起動時 / CPU]  FishModel.cpp                    [毎フレーム / GPU]  FishVS.hlsl
 1. 魚のメッシュを手続き的に生成 (レスト姿勢)        1. 時間 → 再生中のキーフレーム f0, f1 と補間係数 t
 2. 泳ぎの 1 周期を 24 キーフレームに分けて変形      2. VAT から f0, f1 の位置・法線を Load
 3. 各キーフレームの法線を計算                       3. lerp で補間  ← 頂点アニメーション
 4. 位置・法線を VAT (2D テクスチャ) にアップロード   4. 魚ごとの位置・向きでワールド座標へ変換
```

### VAT のレイアウト

```text
           U = 頂点番号 (SV_VertexID) →   幅 = 頂点数 (620)
         +----+----+----+-----+------+
  V = 0  | p0 | p1 | p2 | ... | p619 |   キーフレーム 0 の全頂点の位置
  V = 1  | p0 | p1 | p2 | ... | p619 |   キーフレーム 1
   ...   |                           |
  V = 23 | p0 | p1 | p2 | ... | p619 |   キーフレーム 23 (次は 0 に戻ってループ)
         +---------------------------+
```

| テクスチャ | フォーマット | サイズ |
|---|---|---|
| 位置 | `R32G32B32A32_FLOAT` | 620 × 24 (約 232 KB) |
| 法線 | `R16G16B16A16_FLOAT` | 620 × 24 (約 116 KB) |

魚 1 匹のメッシュは 620 頂点・1088 三角形です。ベイク時に「位相 = フレーム番号 / 24」としているので、最後のフレームの次が先頭フレームとつながり、そのままループ再生できます。

### 頂点シェーダー (抜粋)

```hlsl
// 再生位置 (0〜1 で 1 周期) → キーフレーム番号
const float cycle = gTime * gSwimCyclesPerSecond * fish.animSpeed + fish.animOffset;
const float framePosition = frac(cycle) * gKeyframeCount;
const uint frame0 = min((uint)framePosition, gKeyframeCount - 1);
const uint frame1 = (frame0 + 1) % gKeyframeCount;          // 最後の次は先頭に戻る
const float blend = (gInterpolate != 0) ? saturate(framePosition - (float)frame0) : 0.0;

// SV_VertexID を U、キーフレーム番号を V として読み出し、補間する
const int3 texel0 = int3((int)input.vertexId, (int)frame0, 0);
const int3 texel1 = int3((int)input.vertexId, (int)frame1, 0);
const float3 localPosition = lerp(gVatPositions.Load(texel0).xyz, gVatPositions.Load(texel1).xyz, blend);
const float3 localNormal = normalize(lerp(gVatNormals.Load(texel0).xyz, gVatNormals.Load(texel1).xyz, blend));
```

頂点バッファには、アニメーションしない属性 (模様の計算に使う体軸上の位置など) だけを入れています。位置と法線はすべて VAT から読み出します。

### 1 フレームの描画

1. 定数バッファ (ビュー・プロジェクション行列、時間など) を更新
2. 背景: 頂点バッファなしの全画面三角形で、視線方向に応じた水中のグラデーションを描画
3. 魚: `DrawIndexedInstanced(3264, 魚の数, 0, 0, 0)` の 1 回で全員を描画
4. 4x MSAA の描画結果をバックバッファへ `ResolveSubresource` して `Present`

### ルートシグネチャ

| パラメーター | 種類 | 内容 |
|---|---|---|
| 0 | ルート CBV (`b0`) | シーン定数 (行列、カメラ位置、時間、キーフレーム数、補間の ON / OFF) |
| 1 | ディスクリプタテーブル (`t0`〜`t2`) | VAT 位置テクスチャ / VAT 法線テクスチャ / 魚ごとのパラメーター (`StructuredBuffer`) |

## ファイル構成

```text
DX12_VertexAnimation.sln            ソリューション (Visual Studio 2026)
DX12_VertexAnimation/
├── DX12_VertexAnimation.vcxproj    プロジェクト (x64 / Debug・Release, v145 ツールセット)
├── DX12_VertexAnimation.vcxproj.filters
├── src/
│   ├── main.cpp                    エントリーポイント
│   ├── App.h / App.cpp             ウィンドウ、入力、カメラ、時間の管理
│   ├── Renderer.h / Renderer.cpp   D3D12 の初期化と描画 (VAT の作成・アップロード、PSO、描画ループ)
│   ├── FishModel.h / FishModel.cpp 魚メッシュの手続き的生成と、泳ぎアニメーションのベイク
│   └── D3DUtil.h                   D3D12 用の小さなヘルパー
└── shaders/
    ├── Common.hlsli                共通定義 (定数バッファ、構造体、水の色など)
    ├── FishVS.hlsl                 VAT を読み出す頂点シェーダー (このサンプルの中心)
    ├── FishPS.hlsl                 魚の模様とライティング
    ├── BackgroundVS.hlsl           全画面三角形
    └── BackgroundPS.hlsl           水中の背景
docs/                               README 用の画像
```

## カスタマイズのヒント

| 変えたいもの | 場所 |
|---|---|
| キーフレーム数 (VAT の高さ) | `Renderer::kKeyframeCount` (`Renderer.h`) |
| 泳ぎの速さ (1 秒あたりの周期数) | `Renderer::kSwimCyclesPerSecond` (`Renderer.h`) |
| 魚の数の上限 | `Renderer::kMaxInstanceCount` (`Renderer.h`) |
| 泳ぎ方 (変形の式) | `SwimOffset()` / `DeformSwim()` (`FishModel.cpp`) |
| 魚の形 | `AddBody()` / `AddTailFin()` などのメッシュ生成関数 (`FishModel.cpp`) |
| 群れの配置・色 | `GenerateSchool()` (`Renderer.cpp`) |

**DCC ツールでベイクしたデータを使う場合**: `VertexAnimationData` (`FishModel.h`) を、Houdini や Blender から書き出したデータ (EXR など) で埋めれば、描画側はそのまま再生できます。VAT の列 (頂点番号) とメッシュの頂点の並び順を一致させる必要があります。

**さらに発展させるなら**

- 位置をバウンディングボックス基準の 16 ビット整数に量子化して、メモリを半分にする
- 複数のアニメーション (泳ぐ・旋回する・逃げる) を 1 枚のテクスチャに縦に並べ、魚ごとにクリップを切り替える
- 線形フィルタのサンプラーで、V 方向の補間をハードウェアに任せる
