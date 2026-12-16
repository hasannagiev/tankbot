# TankBot — Android telefonla LLM idarəli tank robot

Telefon robotun **gözü və beynidir**: kameradan görür, səsli əmri eşidir, şəkli LLM-ə (Claude və ya OpenAI-uyğun model) göndərir və gələn cavabı hərəkətə çevirir. **ESP32** isə Bluetooth ilə gələn qısa əmrlərə görə tırtılları fırladır.

```
Səs / mətn əmri
      │
      ▼
Telefon (Chrome, index.html) ── kamera kadrı + əmr ──►  LLM API
      │                       ◄── {"say", "actions", "done"} ──┘
      │  Bluetooth LE: "M 180 180 1200"
      ▼
ESP32 ──► L298N ──► sol tırtıl / sağ tırtıl
```

AI hər addımda 1–3 hərəkət seçir (məs. «45° sağa dön», «20 sm irəli»), robot onları icra edir, telefon yeni şəkil çəkib yenidən soruşur — tapşırıq bitənə qədər (və ya maksimum addım sayına çatana qədər).

Fayllar:

| Fayl | Nədir |
|---|---|
| `tankbot_esp32/tankbot_esp32.ino` | ESP32 firmware-i (motorlar + Bluetooth) |
| `index.html` | Telefonda Chrome-da açılan idarə paneli (kamera, səs, AI, əl ilə idarə, simulyasiya) |

---

## 0. Robot olmadan sınaq — Simulyasiya rejimi

Hissələri almadan telefon tərəfini tam sınamaq olar. Paneldə yuxarıdakı **🧪 Simulyasiya** düyməsini seç (defolt rejim budur). Bu rejimdə əmrlər Bluetooth-a yox, **virtual robota** gedir. Virtual robot ESP32 ilə eyni əmrləri (`M`, `S`, `P`) qəbul edir, eyni 3 saniyəlik avtomatik dayanma qaydasına tabedir və tank kimi hərəkət edir: sol və sağ tırtılın sürəti, dönmə, ±5% «real həyat» sürüşməsi, zəif sürətdə motorun fırlanmaması.

İki görüntü mənbəyi var:

| Rejim | AI nəyi görür | Nə üçün |
|---|---|---|
| **Virtual otaq** | 4×3 m çəkilmiş otaq: rəngli divarlar, qapı, mavi və sarı qutu, qırmızı top, 50 sm-lik plitələr | Telefonu tərpətmədən bütün dövrəni sınamaq: «qırmızı topu tap və yanına get». Robot qutuya və ya divara dəysə dayanır və AI-yə «toqquşdu» məlumatı gedir. |
| **Telefon kamerası** | Telefonun real kamerası | «İnsan robot» rejimi: telefonu əlində tutursan, ekranda 👉 «dön 45°», «irəli 20 sm» kimi göstəriş çıxır və telefon titrəyir — sən telefonu elə tərpədirsən. Xəritə robotun gedəcəyi yolu çəkir. Real otağında AI-nin qərarlarını sınamaq üçün. |

Xəritədə robotun yeri, istiqaməti, görmə sahəsi və keçdiyi yol görünür. Üstündəki sətirdə x/y koordinatları (sm), bucaq və tırtılların sürəti yazılır.

Faydalı məqamlar:

- **Əl ilə idarə**, kalibrləmə düymələri və STOP simulyasiyada da işləyir — bunlar üçün API açarı lazım deyil.
- **AI** üçün API açarı lazımdır (bax: 5-ci bölmə).
- Virtual otaq rejimi kompüterdə Chrome-da da işləyir — Bluetooth və kamera lazım deyil.
- Robot gələndə yuxarıdan **🔵 Real robot**-u seç: kod dəyişmir, əmrlər eyni qalır, sadəcə Bluetooth-a gedir.
- Virtual robotun parametrləri defolt kalibrləməyə uyğundur (180 sürət ≈ 25 sm/san, 170 × 600 ms ≈ 90°). Real robotda kalibrləməni yenidən et (6-cı bölmə).

## 1. Lazım olan hissələr

- **ESP32 DevKit V1 (ESP32-WROOM-32)**. ESP32-S2 olmasın — onda Bluetooth yoxdur.
- **L298N** motor drayveri (və ya daha səmərəli **TB6612FNG** — aşağıya bax)
- 2 DC motorlu **tırtıllı tank şassisi**
- **2 ədəd 18650** Li-ion batareya (2S, 7.4 V) + 2S BMS qoruyucu plata və ya qoruyuculu batareya qutusu + açar (switch)
- ESP32 üçün 5 V qida: kiçik **buck çevirici** (MP1584 / LM2596, 5 V-a ayarlanmış) — və ya sadəcə kiçik powerbank
- Jumper (dupont) naqillər, telefon tutacağı

## 2. Qoşulma

> L298N üzərindəki **ENA və ENB jumper-lərini çıxart** (sürəti ESP32 idarə edəcək). 5V-EN jumper-i yerində qalsın.

| L298N | ESP32 | Qeyd |
|---|---|---|
| ENA | GPIO 32 | sol motor sürəti (PWM) |
| IN1 | GPIO 26 | sol motor istiqaməti |
| IN2 | GPIO 27 | sol motor istiqaməti |
| ENB | GPIO 33 | sağ motor sürəti (PWM) |
| IN3 | GPIO 18 | sağ motor istiqaməti |
| IN4 | GPIO 19 | sağ motor istiqaməti |
| GND | GND | **ortaq torpaq mütləqdir** |
| OUT1 / OUT2 | — | sol motor |
| OUT3 / OUT4 | — | sağ motor |
| 12V (VS) | — | batareya **+** (açar üzərindən) |
| GND | — | batareya **−** |

**ESP32-nin qidası:** buck çeviricinin 5 V çıxışını ESP32-nin **VIN** pininə, GND-ni GND-yə bağla. L298N-in öz 5V pinindən də qidalandırmaq olar, amma batareya zəiflədikcə ESP32 özbaşına yenidən başlaya bilər.

**TB6612FNG ilə (tövsiyə olunur, daha az enerji itirir):** PWMA→32, AIN1→26, AIN2→27, PWMB→33, BIN1→18, BIN2→19, STBY→3.3V, VCC→3.3V, VM→batareya +, bütün GND-lər birlikdə. Kodu dəyişməyə ehtiyac yoxdur.

## 3. Firmware-i yüklə

1. **Arduino IDE 2** quraşdır.
2. *Boards Manager* → «**esp32** by Espressif Systems» quraşdır.
3. *Tools → Board* → **ESP32 Dev Module**.
4. `tankbot_esp32/tankbot_esp32.ino` faylını aç → **Upload**. Yükləmə başlamırsa, ESP32-dəki **BOOT** düyməsini basıb saxla. Kompüter lövhəni görmürsə, CP2102 və ya CH340 drayverini quraşdır.
5. **Test (tırtıllar yerə toxunmasın — robotu nəyinsə üstünə qoy):** *Serial Monitor* → 115200 baud → yaz:
   - `M 150 150 1000` — hər iki tırtıl 1 saniyə irəli
   - `M 150 -150 600` — yerində sağa dönmə
   - `S` — dayan

   Hansısa tırtıl «irəli» əmrində geri fırlanırsa, kodda `INVERT_LEFT` və ya `INVERT_RIGHT`-ı `true` et (və ya motorun iki telinin yerini dəyiş).

## 4. Səhifəni internetə qoy (GitHub Pages)

Bluetooth və kamera yalnız **HTTPS** səhifədə işləyir. Ən asan yol GitHub Pages-dir (pulsuzdur):

1. GitHub-da yeni **public** repo yarat, məs. `tankbot`.
2. `index.html` faylını repoya yüklə (*Add file → Upload files*).
3. *Settings → Pages* → *Source*: **Deploy from a branch** → `main` / `(root)` → *Save*.
4. 1–2 dəqiqə sonra səhifə bu ünvanda açılacaq: `https://İSTİFADƏÇİ-ADIN.github.io/tankbot/`

> Faylda heç bir gizli məlumat yoxdur. **API açarını heç vaxt repoya yazma** — onu yalnız telefondakı Ayarlar bölməsinə daxil et.

## 5. Telefonda quraşdırma

1. Androiddə **Google Chrome** ilə səhifəni aç. Bluetooth və Məkan (Location) açıq olsun. Android 12+ üçün: *Ayarlar → Tətbiqlər → Chrome → İcazələr → Yaxınlıqdakı cihazlar* — icazə ver.
2. **⚙️ Ayarlar** → API açarını yaz.
   - Claude üçün açar: [platform.claude.com](https://platform.claude.com/) → API Keys (hesabda balans olmalıdır).
   - Model: `claude-haiku-5-5` (ən sürətli və ucuz), düşünmə səviyyəsi: `low`.
3. Yuxarıdan **🔵 Real robot** rejimini seç → **🔗 Robota qoşul** → siyahıdan **TankBot**-u seç.
4. **📷 Kameranı aç** → icazə ver.
5. Telefonu robota elə bərkid ki, **arxa kamera qabağa baxsın**.
6. İstəsən Chrome menyusundan *Ana ekrana əlavə et* — tətbiq kimi açılacaq.

## 6. Kalibrləmə (5 dəqiqə)

Ayarlar → Kalibrləmə:

- **«1 san irəli»** bas → robotun getdiyi məsafəni sm ilə ölç → **«Sürət: sm/saniyə»** xanasına yaz.
- **«90° sağa»** bas → az dönürsə «90° dönmə müddəti (ms)»-i artır, çox dönürsə azalt.
- Robot dönmə zamanı yerindən tərpənmirsə, **dönmə sürətini** artır (tank dönəndə daha çox güc lazımdır). L298N ilə adətən 120-dən aşağı sürətlərdə motorlar fırlanmır.

AI məsafəni sm, dönməni dərəcə ilə deyir; telefon bunları sənin kalibrləmənə görə millisaniyəyə çevirir. Kalibrləmə nə qədər dəqiq olsa, robot bir o qədər düzgün hərəkət edər.

## 7. İstifadə

Əmr nümunələri:

- «Qarşında nə görürsən?»
- «Sağa dön və qapını tap»
- «Qırmızı topu tap və yanına get»
- «Divara çatana qədər irəli get, sonra geri qayıt»

Əmr vermək yolları:

- Mətn qutusuna yaz → **➤**
- **🎤 Danış** — bir əmri deyirsən
- **Daimi dinlə** — əmrdən əvvəl oyandırma sözünü de: «**robot**, sola dön» (sözü Ayarlardan dəyişə bilərsən)

**Dayandırmaq:** qırmızı **STOP** düyməsi və ya «**dayan**», «**dur**», «**stop**» de — bu əmr AI-yə getmədən dərhal icra olunur.

**🎮 Əl ilə idarə:** oxları basıb saxla — robot gedir, buraxanda dayanır.

## 8. Təhlükəsizlik

- İlk testləri tırtıllar yerə toxunmadan et.
- Hər hərəkət ən çox **3 saniyə** davam edir, sonra robot özü dayanır. Bluetooth qopanda və ya səhifə arxa plana keçəndə də dayanır.
- Robotda məsafə sensoru yoxdur: AI məsafəni şəkildən təxmin edir və səhv edə bilər. **Pilləkən və hündür kənarlardan uzaq saxla** — kamera aşağıya düşən boşluğu yaxşı görmür.
- Li-ion batareyaları yalnız BMS ilə işlət, qısa qapanmadan qoru, uyğun şarj cihazı ilə və nəzarət altında şarj et.
- API açarı telefondakı brauzerdə saxlanır — telefona çıxışı olan hər kəs onu görə bilər. Konsolda **aylıq xərc limiti** qoy. Ayarlarda «API açarını sil» düyməsi var.

## 9. Xərc

Hər addımda API-yə bir kiçik şəkil (512 px) və qısa mətn gedir. `claude-haiku-5-5` ən ucuz və sürətli seçimdir; qiymətlər üçün: [Claude API pricing](https://platform.claude.com/docs/en/about-claude/pricing). «Maks. addım» ayarı bir tapşırığın xərcini məhdudlaşdırır. Daha mürəkkəb tapşırıqlar üçün `claude-sonnet-5-5` daha ağıllıdır, amma yavaş və bahalıdır.

## 10. Problemlər

| Problem | Həll |
|---|---|
| «Robota qoşul» TankBot-u göstərmir | ESP32-yə qida gəlirmi? Bluetooth və Məkan açıqdırmı? Chrome-a «Yaxınlıqdakı cihazlar» icazəsi verilibmi? Başqa telefon artıq qoşulub? (eyni anda bir qoşulma olur) |
| Robot addımlar arasında dayanıb-gedir | Normaldır: hər addımdan sonra şəkil çəkib AI-nin cavabını gözləyir (adətən 1–3 san). |
| «Claude API: …» xətası | API açarını, hesab balansını və model adını yoxla. |
| Səs tanınmır | İnternet lazımdır. Dili Ayarlardan yoxla və ya əmri yazılı ver. |
| Səsli cavab yoxdur / başqa ləhcədədir | Telefonda həmin dilin TTS səsi yoxdur. Google TTS-ə dil əlavə et və ya «Səsli cavab»ı söndür. |
| Səhifədə qırmızı xəbərdarlıq | Səhifə HTTPS ilə açılmayıb və ya brauzer Chrome deyil. |

## 11. Növbəti addımlar

- **HC-SR04 ultrasəs sensoru** əlavə et ki, ESP32 maneəyə 20 sm qalanda irəli hərəkəti özü bloklasın — AI-dən asılı olmayan aparat qoruması. (Sensorun ECHO çıxışı 5 V-dur, ESP32-yə gərginlik bölücü ilə qoş.)
- Ayarlarda «OpenAI-uyğun API» seçərək başqa provayderlərin vision modellərini sınaya bilərsən.

---

### Protokol (öz kodunu yazmaq istəsən)

Bluetooth LE, Nordic UART Service:

- Servis: `6e400001-b5a3-f393-e0a9-e50e24dcca9e`
- RX (telefon → robot, yazma): `6e400002-…`
- TX (robot → telefon, bildiriş): `6e400003-…`

| Əmr | Mənası |
|---|---|
| `M <sol> <sağ> <ms>` | Tırtıl sürətləri −255..255, müddət 1..3000 ms; vaxt bitəndə robot dayanır və `DONE` göndərir |
| `S` | Dərhal dayan (növbədəki əmrləri də silir) |
| `P` | Yoxlama, cavab: `PONG` |

Bu protokol sadə olduğu üçün robotu «Serial Bluetooth Terminal» və ya «nRF Connect» kimi tətbiqlərlə də əl ilə yoxlaya bilərsən.
