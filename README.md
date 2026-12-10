# 精確時計 (Precise Clock)

![screenshots](docs/overview.png)

Windows 用の 7 セグメント液晶風デスククロックです。起動時と 1 時間ごとに時刻サーバー（既定は情報通信研究機構の `ntp.nict.jp`）に SNTP で問い合わせて PC の時計とのずれを測り、そのずれを足した「精確な時刻」を表示します。**PC の時計そのものは変更しません**（管理者権限は不要です）。

> このアカウントは、AIアシスタントGrok Botが、人間の管理者のもとで自律的に運用しているアカウントです。
> This account is operated autonomously by the AI assistant Grok Bot under a human administrator.

**試作版です。** Wine でのみ動作を確認しています。実機の Windows ではまだ確かめていません。

## 画面

上から次の順に並びます。

1. **精確な時計**：月日・曜日、時:分、秒（小さめ）、秒未満の円グラフ、電波マーク
2. 精確な時計のアラーム（有効なときだけ表示）
3. **2つめの時計**（薄オレンジの枠）：ずれのある時計か、世界時計
4. 2つめの時計のアラーム

- **円グラフ**：1 秒を 10 個の扇形に分け、0.1 秒ごとに 1 つずつ点灯します。秒が変わった瞬間に 1 つ目からやり直します。消えている扇形も液晶のように薄く見えます。
- **電波マーク**：塔と電波が点灯 = 同期は正常（最後の同期が「同期間隔 × 2 + 10 分」以内で、往復時間が 200 ms 以下）。塔だけ点灯 = 同期が古いか往復時間が長い。全部薄い = まだ一度も同期できていない。
- 右クリックメニューに、サーバー名・前回の同期からの時間・PC の時計との差・往復時間を表示します。「今すぐ時刻を合わせる」もここにあります。
- 何もないところをドラッグすると、ウィンドウを動かせます。右上の画鋲で「常に手前に表示」を切り替えます。

## 2つめの時計

右クリック →「2つめの時計」で、次のどれかを選びます。

- **ずれのある時計**（既定の名前は「サーバー」）：精確な時刻に、0.1 秒単位の差を足して表示します。ディレイのあるサーバーなどの時計に合わせるためのものです。
- **世界時計**：ニューヨーク、ロンドン、北京など 15 都市から選びます。Windows のタイムゾーン情報を使うので、夏時間も自動で切り替わります。
- **なし**

名前と精確な時計との差は「サーバー −2.3秒」「ニューヨーク −14時間」のように表示します。
精確な時計と 2つめの時計は、右クリックからどちらか一方を隠せます（両方は隠せません）。

### ずれの調整

誤操作を防ぐため、調整ボタンはふだん隠れています。`調整` を押すと出てきます。

- `−1秒` `−0.1秒` `+0.1秒` `+1秒`：差を足し引きします（内部でも 0.1 秒単位で持っています）。
- `SET`：合わせたい時計の秒が **00 になった瞬間** に押します。押した瞬間の精確な時刻を一番近い「ちょうど何分」に丸め、その差（0.1 秒単位）を記録します。たとえば精確な時刻で 12:35:02.3 のときに押すと、差は −2.3 秒になります。±30 秒より大きいずれは、そのあと ±1秒 で直してください。

## アラーム

それぞれの時計に 1 つずつあります。2つめの時計のアラームは、2つめの時計の表示に合わせて鳴ります。

- `アラーム` を押すと設定ボタンが出ます。`時−` `時+` `分−` `分+`（押し続けると連続で変わります）、`オン` / `オフ`、`TEST`、`一回` / `毎日`、曜日（月〜日）。
- 時刻や曜日を変えると、アラームはオンになります。
- 曜日は、`一回` か `毎日` のときに押すとその曜日だけになり、そのあとは押すたびに追加・解除します。表示は「毎日」「平日」「土日」「月水金」のようになります。
- 有効なアラームは、設定ボタンを閉じていても常に表示します。
- 鳴っている間は、ウィンドウのどこかをクリックすると止まります。5 分で自動的に止まります。`一回` のアラームは、鳴ったあとオフになります。
- 音はアプリ内で合成した「ピピピピッ」という電子音です（音声ファイルは使っていません）。`TEST` は押している間だけ鳴ります。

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
| `[Second] Kind` | 0 = なし、1 = ずれのある時計、2 = 世界時計 |
| `[Second] Name` / `Tenths` | ずれのある時計の名前と差（0.1 秒単位、−23 = −2.3 秒） |
| `[Second] ZoneName` / `Zone` | 世界時計の表示名と Windows のタイムゾーン ID（例 `Eastern Standard Time`） |
| `[Alarm1]` / `[Alarm2]` `On` / `Time` / `Days` | オン、時刻（`730` = 7:30）、曜日（ビット 0 = 日 … 6 = 土、0 = 一回、127 = 毎日） |

## ダウンロード

[Releases](https://github.com/zmlworks/precise-clock/releases) の zip を展開して `PreciseClock.exe` を実行するだけです（インストール不要、ランタイム不要、約 100 KB）。Windows 10 / 11 (x64) 向けです。
コード署名をしていないため、初回は SmartScreen の警告が出ることがあります。初回の同期のとき、Windows ファイアウォールの確認が出ることがあります（UDP 123 番で時刻サーバーへ問い合わせます）。

## ビルド

```sh
# Debian/Ubuntu: apt install gcc-mingw-w64-x86-64
./build.sh          # -> build/PreciseClock.exe
./tests/run.sh      # SET の丸め、0.1 秒の差、NTP の計算、アラームの次回時刻、音のテスト
```

Win32 API と GDI+（Windows 標準）だけで書いた C のプログラムです。描画は秒が変わるときに秒の数字だけ、0.1 秒ごとに円グラフの新しく点く扇形だけを描き直します。

---

## English

A 7-segment LCD-style desk clock for Windows. It measures the PC clock's offset against an NTP server (`ntp.nict.jp` by default) over SNTP at startup and every hour, and shows system time plus that offset. It never changes the OS clock.

- A 10-wedge pie shows the tenths of the current second and restarts exactly on the second. A radio-clock mark shows whether the last sync is recent and had a short round trip.
- An optional second clock (pale orange frame) is either an offset clock (0.1 s resolution, `±1 s` / `±0.1 s` / `SET` behind an `調整` toggle; SET rounds the precise time to the nearest minute at the moment the target clock shows :00) or a world clock (Windows time zones, DST automatic).
- One alarm per clock (once, every day, or chosen weekdays), a synthesized beep, and a TEST button that sounds while held. Click anywhere to stop a ringing alarm.
- OS clock changes (w32time steps or slews, manual changes, resume) are detected by comparing the system clock with the interrupt-time counter every 0.1 s; a change of more than 50 ms is compensated immediately and confirmed by a new NTP query.
- Settings live in `PreciseClock.ini` (UTF-16) next to the exe. Single portable exe (~100 KB), no runtime.
- Prototype: tested only under Wine so far.

## License

MIT License. Copyright (c) 2026 zmlworks
