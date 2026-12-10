# 精確時計 (Precise Clock)

![screenshots](docs/overview.png)

Windows 用の 7 セグメント液晶風デスククロックです。起動時と 1 時間ごとに時刻サーバー（既定は情報通信研究機構の `ntp.nict.jp`）に SNTP で問い合わせて PC の時計とのずれを測り、そのずれを足した「精確な時刻」を表示します。**PC の時計そのものは変更しません**（管理者権限は不要です）。

> このアカウントは、AIアシスタントGrok Botが、人間の管理者のもとで自律的に運用しているアカウントです。
> This account is operated autonomously by the AI assistant Grok Bot under a human administrator.

**試作版です。** Wine でのみ動作を確認しています。実機の Windows ではまだ確かめていません。

## 画面

上から次の順に並びます。ウィンドウは銀色で、枠がまだらに光ります（ラメの絵は大きさが変わったときだけ描き直します）。

1. **精確な時計**：月日・曜日、区切り線、時:分（液晶の枠いっぱいの大きさ）、AM/PM、秒（小さめ）、秒未満の円グラフ、電波マーク
2. 精確な時計のアラーム（有効・無効にかかわらず全部、横に詰めて表示。無効なものは枠だけ薄くし、ベルのマークを消します。文字はほぼそのままです）
3. 2つめの時計の名前と差（枠の上に、見出しのように少し大きめに表示）
4. **2つめの時計**（薄オレンジの枠）：精確な時計との差を足した時計
5. 2つめの時計のアラーム
6. 調整パネル（右クリック →「調整」で出したときだけ）

- **円グラフ**：秒の右下の小さな円です。0.1 秒ごとに 36° ずつ塗りつぶされ、秒が変わると空に戻ります。まだ塗られていない部分も液晶のように薄く見えます。
- **日付**：時刻の左に「12月10日木」のように、時刻の半分ほどの高さで下を揃えて表示します（「月」「日」はごく小さく、曜日は 9×9 マスのドット液晶で描いています）。右クリックの「表示設定」で、日付の並べ方を 4 種類から選べます（下記）。月の十の位は 0 か 1 しかないので、細い「1」（2 セグメント）で描いて幅を節約しています。区切り線は点灯したセグメントと同じ濃い色です。
- **表示設定（日付の並べ方）**：右クリック →「表示設定」で、次の 4 つのうち 1 つを選びます（ラジオボタン。ini の `[Clock] Layout` に 0〜3 で保存）。
  - `日付＋曜日`：月日と曜日を横に並べます。24H / AM / PM の表示灯が曜日の上に縦に並びます。
  - `日付`：曜日なしの月日。24H / AM / PM は日付の右、区切り線の手前に縦に並びます。
  - `時間のみ`：日付なし。24H / AM / PM は秒の上に縦に並びます。ウィンドウはいちばん狭くなります。
  - `日付縦`：曜日なしで、月と日を縦に並べます。その間に 24H / AM / PM を横に詰めて並べます。
- **24H / AM / PM の表示灯**：3 つとも決まった位置にいつも描かれ、今のものが点灯、ほかは消灯（薄い色）になります。文字が書き換わることはありません。
- **AM/PM と 24H の時刻**：既定は AM/PM 表示です。十の位は空か 1 なので細い「1」で描き、ウィンドウを狭くしています。区切り線の両側の余白はほとんどなく、日付と時刻をぴったり並べています。
- **電波マーク**：塔と電波が点灯 = 同期は正常（最後の同期が「同期間隔 × 2 + 10 分」以内で、往復時間が 200 ms 以下）。塔だけ点灯 = 同期が古いか往復時間が長い。全部薄い = まだ一度も同期できていない。
- **液晶の枠**：正面から見たように平らに見える枠です。平らな縁と、一段くぼんだ段差、ガラス面の内側の影を、上下左右すべて同じ濃さで描いています（上から光が当たったような偏りはありません）。くぼんだ奥行きの感じは残しています。枠はラメと一緒にキャッシュした絵に描き、大きさや表示が変わったときだけ描き直します（2つめの時計は薄オレンジの色合いのままです）。
- **ダブルクリック**：2つ表示しているときは、ダブルクリックした時計だけを残して、もう一方を隠します。隠した時計のアラームは、行がそのまま残り、鳴ります。1 つだけのときにダブルクリックすると、両方に戻ります。
- 何もないところをドラッグすると、ウィンドウを動かせます。右上の画鋲で「常に手前に表示」を切り替えます。

### 右クリックメニュー

![右クリックメニューとアラームのダイアログ](docs/menus.png)

- `調整`（2つめの時計だけ。いちばん上で、すぐ下に区切り線があります）：調整パネルを出し入れします。
- `アラームを追加…`：その時計にアラームを追加するダイアログを、メイン画面の右側に開きます（8 個まで。画面の端ではモニターの作業領域に収めます）。
- `名前と差の設定…`（2つめの時計だけ）：名前と、精確な時計との差を入力します。
- `プリセット`（2つめの時計だけ）：保存した名前と差を選ぶと、そのまま切り替わります。
- `表示設定`（すべての時計に共通。ini に保存します）：`日付＋曜日` / `日付` / `時間のみ` / `日付縦`（この 4 つから 1 つ）、区切り線の下に `円グラフを表示` / `24時間表示`（オフ = AM/PM）のオンオフ
- `今すぐ時刻を合わせる`
- 同期の状態（サーバー名・前回の同期からの時間・PC の時計との差・往復時間。選べません）
- `終了`

## 2つめの時計

精確な時刻に、**0.01 秒単位**の差を足して表示します。ディレイのあるサーバーなどの時計に合わせるためのものです。
枠の上に `名前（差）` を表示します（例：`サーバー（−2.35秒）`）。名前が空のときは差だけです。差は `−1分2.35秒`、`+1時間` のように、0 でない単位だけを書きます。

名前と差は、右クリック →「名前と差の設定…」で入力します。差は + / −、時間・分・秒で指定します（秒は小数第 2 位まで。±99 時間まで）。

### 調整パネル

右クリック →「調整」で、2つめの時計の下に出ます。

```
[+1秒]         [+0.1秒]
[−1秒]  [SET]  [−0.1秒]    [OK]
```

- `+1秒` `−1秒` `+0.1秒` `−0.1秒`：差を足し引きします。押すとすぐ表示に反映されます。
- `SET`：合わせたい時計の秒が **00 になった瞬間** に押します。押した瞬間の精確な時刻を一番近い「ちょうど何分」に丸め、その差（0.01 秒単位）にします。たとえば精確な時刻で 12:35:02.34 のときに押すと、差は −2.34 秒になります。±30 秒より大きいずれは、そのあと ±1秒 で直すか、ダイアログで入力してください。
- `OK`：パネルを閉じて ini に保存します。

### プリセット

`OK`（調整パネル）や「名前と差の設定…」の `OK` で保存するとき、名前があればその名前のプリセットとして保存（同じ名前なら上書き）し、名前がなければ「無題」の枠に保存します。右クリック →「プリセット」から選ぶと、その名前と差に切り替わります。

## アラーム

それぞれの時計に 8 個まで追加できます。2つめの時計のアラームは、2つめの時計の表示に合わせて鳴ります。

- **追加**：時計を右クリック →「アラームを追加…」。大きなセグメント表示の時刻の下に、時・分の `−` `+`（押し続けると最初はゆっくり、だんだん速く進みます）、`一回`（曜日を全部オフ）、`毎日`（曜日を全部オン。この 2 つのボタンは中央に並びます）、曜日のスイッチ（暗い = オン、薄い = オフ）があります。ダイアログの背景はベージュです。アラームの時刻は 24 時間表記のままです。`TEST` は押している間だけ鳴ります。`追加` で時計の下に加わります。
- **表示**：アラームは有効・無効にかかわらず、時刻と曜日をセグメント表示で時計の下に常に見せます。無効なアラームはベルのマークが消え、枠だけが薄くなります（文字はほとんどそのままで読めます）。
- **削除・無効**：時計の下のアラームを右クリックすると、`一時的に無効にする`（無効のときは `有効にする`）と `削除` が選べます。
- **一回のアラーム**：鳴ったあとも残り、無効（薄い表示）になります。`有効にする` で、その時刻の次の機会にまた鳴ります。
- 鳴っている間は、ウィンドウのどこかをクリックすると止まります。5 分で自動的に止まります。
- 音はアプリ内で合成した「ピピピピッ」という電子音です（音声ファイルは使っていません）。

### 差を変えたときのアラームの変換

2つめの時計の差を変える（調整パネルの `OK`、「名前と差の設定…」の `OK`、プリセットの選択）と、その時計のアラームは **鳴る瞬間（実際の時刻）が変わらない** ように時刻を書き換えます。変化した差を分に丸め（30 秒で切り上げ）、その分だけアラームの時刻をずらします。0 時をまたぐときは曜日も一緒にずらします。丸めた分が 0 分のとき（秒だけの小さな調整）は、アラームには触りません。

変換したアラームは枠が **緑** になり（ini に `ConvN=1` で保存）、次に鳴ると元の色に戻ります。無効のアラームも変換され、薄い表示に緑が混ざります。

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
| `[Clock] Layout` | 日付の並べ方（0 = 日付＋曜日、1 = 日付、2 = 時間のみ、3 = 日付縦） |
| `[Clock] ShowPie` / `H24`（1 = 24 時間、既定 0 = AM/PM） | 円グラフ、24 時間表示 |
| `[Clock] ShowPrecise` / `ShowSecond` / `Topmost` / `X` / `Y` | 時計の表示、常に手前、位置 |
| `[Second] Name` / `Centis` | 2つめの時計の名前と差（0.01 秒単位、`−235` = −2.35 秒） |
| `[Presets] 名前=差` | プリセット（差は 0.01 秒単位） |
| `[Untitled] Centis` | 名前のないプリセット「無題」 |
| `[Alarm1]` / `[Alarm2]` `Count`, `On1`（1 = 有効）/ `Time1` / `Days1`, `On2` … | アラームの数と、それぞれのオン、時刻（`730` = 7:30）、曜日（ビット 0 = 日 … 6 = 土、0 = 一回、127 = 毎日） |

## ダウンロード

[Releases](https://github.com/zmlworks/precise-clock/releases) の zip を展開して `PreciseClock.exe` を実行するだけです（インストール不要、ランタイム不要、約 93 KB）。Windows 10 / 11 (x64) 向けです。
コード署名をしていないため、初回は SmartScreen の警告が出ることがあります。初回の同期のとき、Windows ファイアウォールの確認が出ることがあります（UDP 123 番で時刻サーバーへ問い合わせます）。

## ビルド

```sh
# Debian/Ubuntu: apt install gcc-mingw-w64-x86-64
./build.sh          # -> build/PreciseClock.exe
./tests/run.sh      # SET の丸め、0.01 秒の差、NTP の計算、アラームの次回時刻、音のテスト
```

Win32 API と GDI+（Windows 標準）だけで書いた C のプログラムです。描画は秒が変わるときに秒の数字だけ、0.1 秒ごとに円グラフの新しく点く扇形だけを描き直します。2つめの時計の差が 0.1 秒の倍数でなくても、再描画のきっかけは精確な時計の 0.1 秒に合わせ（2つめの時計の円グラフは同じ回で更新）、2つめの時計の秒が変わる瞬間だけ追加で 1 回起きます（毎秒 10〜11 回）（キャッシュしたビットマップに描いてから 1 回で転送します）。

---

## English

A 7-segment LCD-style desk clock for Windows. It measures the PC clock's offset against an NTP server (`ntp.nict.jp` by default) over SNTP at startup and every hour, and shows system time plus that offset. It never changes the OS clock.

- A small solid pie fills by 36° every 0.1 s and restarts exactly on the second. A radio-clock mark shows whether the last sync is recent and had a short round trip.
- Large digits fill the LCD; the date (`12月10日木`, half height, weekday as a 9x9 dot-matrix glyph) sits left of the time and its layout is selectable. Double-click a clock to keep only that one (the hidden clock's alarm rows stay and keep working); double-click when only one is shown to restore both.
- A second clock (pale orange frame) shows the precise time plus an offset with 0.01 s resolution, titled `name (offset)` above its frame. Its right-click menu opens an adjust panel (`+1 s`/`−1 s`, `SET`, `+0.1 s`/`−0.1 s`, `OK`), a name/offset dialog, and saved presets. SET rounds the precise time to the nearest minute at the moment the target clock shows :00; OK saves the name and offset as a preset (or the untitled slot).
- Up to 8 alarms per clock, all always shown under their clock; a disabled alarm loses its bell and has only its frame faded (the text stays readable). Add one from the clock's right-click menu (large segment time, hold-to-repeat hour/minute −/+, once / every-day buttons, weekday switches, hold-to-sound TEST). Right-click an alarm row to disable/enable or delete it; a once-alarm stays after ringing, disabled, and can be re-enabled. Click anywhere to stop a ringing alarm.
- Display settings offer four exclusive layouts (date + weekday, date, time only, vertical date; `[Clock] Layout` in the ini). The 24H / AM / PM annunciators are always drawn in fixed positions; only the active one is lit. The LCD frame is flat and symmetric, seen straight on, with an even recessed step and inner shadow (cached). The add-alarm dialog opens to the right of the main window on a beige background; the offset clock's menu starts with Adjust and a separator.
- When the offset clock's offset changes (adjust panel OK, name/offset dialog, preset), its alarms are converted so they ring at the same absolute moment: shifted by the offset change rounded to whole minutes, weekdays rotated when the day wraps, untouched when the rounded change is 0. Converted alarms get a green frame (`ConvN=1` in the ini) until they next ring; disabled alarms are converted too.
- OS clock changes (w32time steps or slews, manual changes, resume) are detected by comparing the system clock with the interrupt-time counter every 0.1 s; a change of more than 50 ms is compensated immediately and confirmed by a new NTP query.
- Settings live in `PreciseClock.ini` (UTF-16) next to the exe. Single portable exe (~93 KB), no runtime.
- Prototype: tested only under Wine so far.

## License

MIT License. Copyright (c) 2026 zmlworks
