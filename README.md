# 精確時計 (Precise Clock)

![screenshots](docs/overview.png)

Windows 用の 7 セグメント液晶風デスククロックです。起動時と 1 時間ごとに時刻サーバー（既定は情報通信研究機構の `ntp.nict.jp`）に SNTP で問い合わせて PC の時計とのずれを測り、そのずれを足した「精確な時刻」を表示します。**PC の時計そのものは変更しません**（管理者権限は不要です）。

> このアカウントは、AIアシスタントGrok Botが、人間の管理者のもとで自律的に運用しているアカウントです。
> This account is operated autonomously by the AI assistant Grok Bot under a human administrator.

**試作版です。** Wine でのみ動作を確認しています。実機の Windows ではまだ確かめていません。

## 画面

上から次の順に並びます。ウィンドウは銀色で、枠がまだらに光ります（ラメの絵は大きさが変わったときだけ描き直します）。

1. **精確な時計**：月日・曜日、区切り線、時:分、秒（小さめ）、秒未満の円グラフ、電波マーク
2. 精確な時計のアラーム（有効なときだけ表示）
3. **2つめの時計**（薄オレンジの枠）：精確な時計との差を足した時計
4. 2つめの時計のアラーム（有効なときだけ表示）

- **円グラフ**：秒の数字より一回り小さく、秒の右下にあります。1 秒を 10 個の扇形に分け、0.1 秒ごとに 1 つずつ点灯します。消えている扇形も液晶のように薄く見えます。
- **日付**：時刻の左に「12月10日木」のように表示します（「月」「日」はごく小さく、曜日は漢字をセグメント風に描いています）。右クリックの「月日・曜日を表示」で全部の時計をまとめて出し入れでき、隠すとウィンドウが狭くなります。
- **電波マーク**：塔と電波が点灯 = 同期は正常（最後の同期が「同期間隔 × 2 + 10 分」以内で、往復時間が 200 ms 以下）。塔だけ点灯 = 同期が古いか往復時間が長い。全部薄い = まだ一度も同期できていない。
- **ダブルクリック**：その時計を隠します。1 つだけ表示しているときにダブルクリックすると、両方に戻ります。
- 何もないところをドラッグすると、ウィンドウを動かせます。右上の画鋲で「常に手前に表示」を切り替えます。

### 右クリックメニュー

![右クリックメニューと設定ダイアログ](docs/menus.png)

- `アラーム設定…`：その時計のアラームの設定ダイアログを開きます。
- `アラームを有効にする`：オン / オフ。
- `名前と差の設定…`（2つめの時計だけ）：名前と、精確な時計との差を入力します。
- `月日・曜日を表示`
- `今すぐ時刻を合わせる`
- 同期の状態（サーバー名・前回の同期からの時間・PC の時計との差・往復時間。選べません）
- `終了`

## 2つめの時計

精確な時刻に、**0.01 秒単位**の差を足して表示します。ディレイのあるサーバーなどの時計に合わせるためのものです。
左上に `名前（差）` を表示します（例：`会議室（−2.35秒）`）。名前が空のときは差だけです。差は `−1分2.35秒`、`+1時間` のように、0 でない単位だけを書きます。

名前と差は、右クリック →「名前と差の設定…」で入力します。差は + / −、時間・分・秒で指定します（秒は小数第 2 位まで。±99 時間まで）。

### ずれの調整

誤操作を防ぐため、調整ボタンはふだん隠れています。`調整` を押すと出てきます。

- `−1秒` `−0.1秒` `+0.1秒` `+1秒`：差を足し引きします。
- `SET`：合わせたい時計の秒が **00 になった瞬間** に押します。押した瞬間の精確な時刻を一番近い「ちょうど何分」に丸め、その差（0.01 秒単位）を記録します。たとえば精確な時刻で 12:35:02.34 のときに押すと、差は −2.34 秒になります。±30 秒より大きいずれは、そのあと ±1秒 で直すか、ダイアログで入力してください。

## アラーム

それぞれの時計に 1 つずつあります。2つめの時計のアラームは、2つめの時計の表示に合わせて鳴ります。

- 右クリック →「アラーム設定…」のダイアログで、`オン`、時・分、`一回` / `毎日` / `曜日`（月〜日のチェック）を設定します。変更はすぐに反映されます。
- `TEST` は押している間だけ鳴ります。
- 有効なアラームは、時刻と曜日をセグメント表示で常に見せます。
- 鳴っている間は、ウィンドウのどこかをクリックすると止まります。5 分で自動的に止まります。`一回` のアラームは、鳴ったあとオフになります。
- 音はアプリ内で合成した「ピピピピッ」という電子音です（音声ファイルは使っていません）。

## OS の時刻同期との関係

- Windows 自身（Windows Time サービス）が裏で時計を合わせると、このアプリが持っている「ずれ」は合わなくなります。そこで、このアプリは PC の時計を、時刻合わせの影響を受けない Windows の内部カウンター（スリープ中も進む割り込み時間）と 0.1 秒ごとに比べています。両者の差が 50 ms を超えて変わったら、誰かが PC の時計を動かしたと判断し、その分だけずれを直してから、時刻サーバーにも問い合わせ直します（問い合わせは 10 分に 1 回まで）。
- `WM_TIMECHANGE`（時計が設定されたときの通知）、スリープからの復帰でも問い合わせ直します。
- Windows が時計を少しずつ進め遅らせして合わせる場合（スルー）は通知がありません。50 ms を超えたところで上の比較が気付き、それより小さい分は 1 時間ごとの同期で直ります。

## 設定ファイル

設定は exe と同じフォルダの `PreciseClock.ini`（UTF-16）に保存します。アプリが作るので、ふつうは触る必要はありません。手で作るときは UTF-16 LE で保存してください。

| キー | 意味 |
|---|---|
| `[Clock] Server` | 時刻サーバー（既定 `ntp.nict.jp`） |
| `[Clock] SyncMinutes` | 同期の間隔（分、既定 60、最小 10） |
| `[Clock] ShowDate` / `ShowPrecise` / `ShowSecond` / `Topmost` / `X` / `Y` | 表示の状態と位置 |
| `[Second] Name` / `Centis` | 2つめの時計の名前と差（0.01 秒単位、`−235` = −2.35 秒） |
| `[Alarm1]` / `[Alarm2]` `On` / `Time` / `Days` | オン、時刻（`730` = 7:30）、曜日（ビット 0 = 日 … 6 = 土、0 = 一回、127 = 毎日） |

## ダウンロード

[Releases](https://github.com/zmlworks/precise-clock/releases) の zip を展開して `PreciseClock.exe` を実行するだけです（インストール不要、ランタイム不要、約 100 KB）。Windows 10 / 11 (x64) 向けです。
コード署名をしていないため、初回は SmartScreen の警告が出ることがあります。初回の同期のとき、Windows ファイアウォールの確認が出ることがあります（UDP 123 番で時刻サーバーへ問い合わせます）。

## ビルド

```sh
# Debian/Ubuntu: apt install gcc-mingw-w64-x86-64
./build.sh          # -> build/PreciseClock.exe
./tests/run.sh      # SET の丸め、0.01 秒の差、NTP の計算、アラームの次回時刻、音のテスト
```

Win32 API と GDI+（Windows 標準）だけで書いた C のプログラムです。描画は秒が変わるときに秒の数字だけ、0.1 秒ごとに円グラフの新しく点く扇形だけを描き直します（キャッシュしたビットマップに描いてから 1 回で転送します）。

---

## English

A 7-segment LCD-style desk clock for Windows. It measures the PC clock's offset against an NTP server (`ntp.nict.jp` by default) over SNTP at startup and every hour, and shows system time plus that offset. It never changes the OS clock.

- A 10-wedge pie shows the tenths of the current second and restarts exactly on the second. A radio-clock mark shows whether the last sync is recent and had a short round trip.
- A second clock (pale orange frame) shows the precise time plus an offset with 0.01 s resolution, labelled `name (offset)`; set the name and offset from its right-click menu. `±1 s` / `±0.1 s` / `SET` sit behind an `調整` toggle; SET rounds the precise time to the nearest minute at the moment the target clock shows :00.
- Date (`12月10日木`, weekday drawn in segment style) sits left of the time and can be hidden. Double-click a clock to hide it; double-click when only one is shown to restore both.
- One alarm per clock, set from its right-click menu (once, every day, or chosen weekdays), a synthesized beep, and a TEST button that sounds while held. Click anywhere to stop a ringing alarm.
- OS clock changes (w32time steps or slews, manual changes, resume) are detected by comparing the system clock with the interrupt-time counter every 0.1 s; a change of more than 50 ms is compensated immediately and confirmed by a new NTP query.
- Settings live in `PreciseClock.ini` (UTF-16) next to the exe. Single portable exe (~100 KB), no runtime.
- Prototype: tested only under Wine so far.

## License

MIT License. Copyright (c) 2026 zmlworks
