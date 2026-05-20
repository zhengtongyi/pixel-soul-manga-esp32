from __future__ import annotations

import asyncio
import logging
import time
from collections.abc import Awaitable, Callable
from dataclasses import dataclass

from cloud_new.audio import normalize_tts_audio
from cloud_new.clients.agent_client import AgentClient, AgentClientError, AgentRequest, AgentRequestMetadata
from cloud_new.clients.asr_client import ASR_PROVIDER_BUSY, AsrAudioMetadata, AsrClient, AsrError, AsrRequest
from cloud_new.clients.tts_client import (
    TTS_PROVIDER_BUSY,
    TtsClient,
    TtsError,
    TtsOutputConfig,
    TtsRequest,
    TtsRequestMetadata,
    TtsVoiceConfig,
)
from cloud_new.pipeline.types import AudioTurnInput


_LOG = logging.getLogger(__name__)


def _elapsed_ms(started: float) -> int:
    return int((time.monotonic() - started) * 1000)


# 只按句末标点切 TTS；逗号、小数点不切，避免把短回复和天气数值拆碎。
_SENTENCE_PUNCTUATION = set("。！？!?")
_DISPLAY_EXTRA_CHARS = set(
    "，。！？、；：“”‘’（）《》〈〉【】〔〕「」『』—…·～￥％＋－＝／＃＠＆＊,.!?;:\"'()[]{}<>~+-=/#@&*%"
)
_TRANSCRIPT_PUNCTUATION = set("。！？!?；;，,、：:.")
_NOISE_TRANSCRIPT_PUNCTUATION = _TRANSCRIPT_PUNCTUATION | set(" \t\r\n\"'“”‘’（）()【】[]{}<>《》…~～")
_NOISE_FILLER_CHARS = set("嗯啊呃哦喔唔咳哈哼")
_NOISE_ASCII_TEXTS = {"ah", "uh", "um", "hmm", "hm", "mm", "er", "eh"}
_SHORT_REPLY_HINT = (
    "请用自然口语短句回答。优先一到两句，每句10到20个汉字。"
    "仅使用3500常用汉字和常见标点，数字请改用中文数字表达。"
    "不要输出表情符号、英文、阿拉伯数字和生僻字。"
)
# 必须和 AI Footer 字库一致；不在集合内的 LLM 输出字符会被丢弃。
_SENTENCE_CHARS = set(
    " !\"#$%&'()*+,-./0123456789:;<=>?@ABCDEFGHIJKLMNOPQRSTUVWXYZ[\\]^_`abcdefghijklmnopqrstuvwxyz{|}~一"
    "丁七万丈三上下不与丐丑专且世丘丙业丛东丝丢两严丧个中丰串临丸丹为主丽举乃久么义之乌乍乎乏乐乒乓乔乖乘乙九乞也习乡书买乱乳了予争事二于亏云互五井亚些亡交亥亦产亩享京亭亮亲人亿什仁仅仆仇今介仍从仑"
    "仓仔他仗付仙代令以仪们仰仲件价任份仿企伊伍伏伐休众优伙会伞伟传伤伦伪伯估伴伶伸伺似佃但位低住佑体何余佛作你佣佩佳使侄侈例侍供依侠侣侥侦侧侨侮侯侵便促俄俊俏俐俗俘保信俩俭修俯俱俺倍倒倔倘候倚借倡"
    "倦债值倾假偎偏做停健偶偷偿傀傅傍储催傲傻像僚僧僵僻儒儡儿允元兄充兆先光克免兑兔党兜兢入全八公六兰共关兴兵其具典养兼兽冀内冈册再冒冕冗写军农冠冤冬冯冰冲决况冶冷冻净凄准凉凌减凑凛凝几凡凤凫凭凯凰"
    "凳凶凸凹出击函凿刀刁刃分切刊刑划列刘则刚创初删判刨利别刮到制刷券刹刺刻刽剂剃削前剑剔剖剥剧剩剪副割剿劈力劝办功加务劣动助努劫励劲劳势勃勇勉勋勒勘募勤勺勾勿匀包匆匈匕化北匙匠匣匪匹区医匾匿十千升"
    "午半华协卑卒卓单卖南博卜占卡卢卤卦卧卫印危即却卵卷卸卿厂厅历厉压厌厕厘厚原厢厦厨去县参又叉及友双反发叔取受变叙叛叠口古句另叨只叫召叭叮可台史右叶号司叹叼叽吁吃各吆合吉吊同名后吏吐向吓吕吗君吝吞"
    "吟吠否吧吨吩含听吭吮启吱吴吵吸吹吻吼呀呆呈告呐呕员呛呜呢周味呵呻呼命咆和咏咐咒咕咖咙咧咨咪咬咱咳咸咽哀品哄哆哈响哎哑哗哟哥哨哩哪哭哮哲哺哼唁唆唇唉唐唠唤唧唬售唯唱唾啃啄商啊啡啤啥啦啰啸啼喂善喇"
    "喉喊喘喜喝喧喳喷喻嗅嗓嗜嗡嗤嗦嗽嘀嘁嘉嘱嘲嘴嘶嘹嘿器噩噪嚎嚣嚷嚼囊囚四回因团囤园困囱围固国图圃圆圈土圣在地场圾址均坊坎坏坐坑块坚坛坝坞坟坠坡坤坦坪坯坷垂垃垄型垒垛垢垦垫垮埂埃埋城域埠培基堂堆堕"
    "堡堤堪堰堵塌塑塔塘塞填境墅墓墙增墨墩壁壕壤士壮声壳壶壹处备复夏夕外多夜够大天太夫夭央夯失头夷夸夹夺奄奇奈奉奋奏契奔奕奖套奠奢奥女奴奶奸她好如妄妆妇妈妒妓妖妙妥妨妹妻姆姊始姐姑姓委姚姜姥姨姻姿威"
    "娃娄娇娘娜娩娱娶婆婉婚婴婶婿媒媚媳嫁嫂嫉嫌嫡嫩嬉子孔孕字存孙孝孟季孤学孩孵孽宁它宅宇守安宋完宏宗官宙定宛宜宝实宠审客宣室宦宪宫宰害宴宵家容宽宾宿寂寄密寇富寒寓寝寞察寡寥寨寸对寺寻导寿封射将尉尊"
    "小少尔尖尘尚尝尤就尸尺尼尽尾尿局屁层居屈屉届屋屎屏屑展属屠屡履屯山屹屿岁岂岔岖岗岛岩岭岳岸峡峦峭峰峻崇崎崔崖崩崭嵌巍川州巡巢工左巧巨巩巫差己已巴巷巾币市布帅帆师希帐帕帖帘帚帜帝带席帮常帽幅幌幔"
    "幕幢干平年并幸幻幼幽广庄庆庇床序庐库应底店庙府庞废度座庭庵庶康庸廉廊廓延廷建开异弃弄弊式弓引弛弟张弥弦弧弯弱弹强归当录形彤彩彪彬彭彰影役彻彼往征径待很徊律徐徒得徘御循微德徽心必忆忌忍志忘忙忠忧"
    "快忱念忽忿怀态怎怒怔怕怖怜思怠急性怨怪怯总恃恋恍恐恒恕恢恤恨恩恬恭息恰恳恶恼悄悉悍悔悟悠患悦您悬悯悲悴悼情惊惋惑惕惜惠惦惧惨惩惫惭惯惰想惶惹愁愈愉意愕愚感愤愧愿慈慌慎慕慢慧慨慰慷憋憎憔憨憾懂懈"
    "懊懒懦戈戏成我戒或战戚截戳戴户房所扁扇手才扎扑扒打扔托扛扣执扩扫扬扭扮扯扰扳扶批扼找承技抄把抑抒抓投抖抗折抚抛抠抡抢护报披抬抱抵抹押抽拂拄担拆拇拉拌拍拐拒拓拔拖拗拘拙招拜拟拢拣拥拦拧拨择括拭拯"
    "拱拳拴拷拼拾拿持挂指按挎挑挖挚挟挠挡挣挤挥挨挪挫振挺挽捂捅捆捉捌捍捎捏捐捕捞损捡换捣捧据捶捷捺捻掀掂授掉掌掏掐排掖掘掠探接控推掩措掰掷掸掺揉揍描提插揖握揣揩揪揭援揽搀搁搂搅搏搓搔搜搞搪搬搭携摄"
    "摆摇摊摔摘摧摩摸摹撇撑撒撕撞撤撩撬播撮撰撵撼擂擅操擎擒擦攀攒攘支收改攻放政故效敌敏救教敛敞敢散敦敬数敲整敷文斋斑斗料斜斟斤斥斧斩断斯新方施旁旅旋族旗无既日旦旧旨早旬旭旱时旷旺昂昆昌明昏易昔昙星"
    "映春昧昨昭是昵昼显晃晋晌晒晓晕晚晤晦晨普景晰晴晶智晾暂暇暑暖暗暮暴曙曲更曹曼曾替最月有朋服朗望朝期朦木未末本术朱朴朵机朽杀杂权杆杈杉李杏材村杖杜束杠条来杨杭杯杰松板极构枉析枕林枚果枝枢枣枪枫枯"
    "架枷柄柏某柑柒染柔柜柠查柬柱柳柴柿栅标栈栋栏树栓栖栗校株样核根格栽桂桃桅框案桌桐桑档桥桦桨桩桶梁梅梆梗梢梦梧梨梭梯械梳检棉棋棍棒棕棘棚棠森棱棵棺椅植椎椒椭椰椿楔楚楞楣楷楼概榄榆榔榕榛榜榨榴槐槽"
    "樊樟模横樱橄橘橙橡橱檀檐檩檬欠次欢欣欧欲欺款歇歉歌止正此步武歧歪歹死歼殃殉殊残殖殴段殷殿毁毅母每毒比毕毙毛毡毫毯氏民氓气氛氢氧氨氮氯水永汁求汇汉汗汛汞江池污汤汪汰汹汽沃沈沉沐沙沛沟没沥沦沧沪沫"
    "沮河沸油治沼沽沾沿泄泉泊泌法泛泞泡波泣泥注泪泰泳泵泻泼泽洁洋洒洗洛洞津洪洲活洼洽派流浅浆浇浊测济浑浓浙浦浩浪浮浴海浸涂消涉涌涎涕涛涝涡涣涤润涧涨涩涮涯液涵淀淆淋淌淑淘淡淤淫淮深淳混淹添清渊渐渔"
    "渗渠渡渣渤温港渴游渺湃湖湘湾湿溃溅溉源溜溢溪溯溶溺滋滑滓滔滚滞满滤滥滨滩滴漂漆漏漓演漠漩漫漱漾潘潜潦潭潮澄澈澎澜澡澳激濒瀑灌火灭灯灰灵灶灸灼灾灿炉炊炎炒炕炫炬炭炮炸点炼烁烂烈烘烙烛烟烤烦烧烫热"
    "烹焊焕焙焚焦焰然煌煎煞煤照煮熄熊熏熔熙熟熬燃燎燕燥爆爪爬爱爵父爷爸爹爽片版牌牍牙牛牡牢牧物牲牵特牺犀犁犬犯状犹狂狈狐狗狞狠狡独狭狮狰狱狸狼猎猖猛猜猩猪猫猬献猴猾猿玄率玉王玖玛玩玫环现玲玷玻珊珍"
    "珠班球琅理琉琐琢琳琴琼瑞瑟瑰璃璧瓜瓢瓣瓤瓦瓮瓶瓷甘甚甜生甥用甩甫田由甲申电男甸画畅界畏畔留畜略畦番畴畸疆疏疑疗疙疚疟疤疫疮疯疲疹疼疾病症痊痒痕痘痛痢痪痰痴痹瘟瘤瘦瘩瘪瘫瘸瘾癌癞癣登白百皂的皆皇"
    "皮皱皿盅盆盈益盏盐监盒盔盖盗盘盛盟目盯盲直相盹盼盾省眉看真眠眨眯眶眷眼着睁睛睡督睦睬睹瞄瞎瞒瞧瞪瞬瞭瞳瞻矗矛矢知矩矫短矮石矾矿码砂砌砍研砖砚砰破砸砾础硅硕硝硫硬确硼碉碌碍碎碑碗碘碟碧碰碱碳碴碾"
    "磁磅磕磨磷磺礁示礼社祈祖祝神祟祠祥票祭祷祸禀禁福离禽禾秀私秃秆秉秋种科秒秕秘租秤秦秧秩秫积称秸移秽稀程稍税稚稠稳稻稼稽稿穆穗穴究穷空穿突窃窄窍窑窒窖窗窘窜窝窟窥窿立竖站竞竟章竣童竭端竹竿笆笋笑"
    "笔笙笛笤符笨第笼等筋筏筐筑筒答策筛筝筷筹签简箍箕算管箩箫箭箱篇篓篙篡篮篱篷簇簸簿籍米类籽粉粒粗粘粟粤粥粪粮粱粹精糊糕糖糙糜糟糠糯系紊素索紧紫累絮繁纠红纤约级纪纫纬纯纱纲纳纵纷纸纹纺纽线练组绅细"
    "织终绊绍绎经绑绒结绕绘给络绝绞统绢绣继绩绪续绰绳维绵绷绸综绽绿缀缅缆缎缓缔缕编缘缚缝缠缤缨缩缭缰缴缸缺罐网罕罗罚罢罩罪置署羊美羔羞羡群羹羽翁翅翎翔翘翠翩翰翻翼耀老考者而耍耐耕耗耙耳耸耻耽耿聂聊"
    "聋职联聘聚聪肃肄肆肉肋肌肖肘肚肛肝肠股肢肤肥肩肪肮肯育肴肺肾肿胀胁胃胆背胎胖胚胜胞胡胧胯胰胳胶胸能脂脆脉脊脏脐脑脓脖脚脯脱脸脾腊腋腌腐腔腕腥腮腰腹腺腻腾腿膀膊膏膘膛膜膝膨膳臀臂臊臣自臭至致臼舀"
    "舅舆舌舍舒舔舞舟航般舰舱舵舶舷船艇艘良艰色艳艺艾节芋芍芒芙芜芝芥芦芬芭芯花芳芹芽苇苍苏苔苗苛苞苟若苦苫英苹茁茂范茄茅茉茎茧茫茬茴茵茶茸荆草荐荒荔荚荞荠荡荣荤荧药荷荸莉莫莱莲获莹莺莽菇菊菌菜菠菩"
    "菱菲萄萌萍萎萝萤营萧萨落著葛葡董葫葬葱葵蒂蒋蒙蒜蒲蒸蒿蓄蓉蓖蓝蓬蔑蔓蔗蔚蔫蔬蔼蔽蕉蕊蕴蕾薄薇薛薪薯藏藐藕藤藻蘑蘸虎虏虐虑虚虫虱虹虽虾蚀蚁蚂蚊蚌蚓蚕蚜蚣蚤蚪蚯蛀蛆蛇蛉蛋蛔蛙蛛蛤蛮蛹蛾蜀蜂蜈蜒蜓蜕"
    "蜗蜘蜜蜡蜻蝇蝉蝌蝎蝗蝙蝠蝴蝶螃融螟螺蟀蟆蟋蟹蠕蠢血衅行衍衔街衙衡衣补表衩衫衬衰衷袁袄袋袍袒袖袜被袭袱裁裂装裆裉裕裙裤裳裸裹褂褐褒褥襟西要覆见观规觅视览觉角解触言誉誊誓警譬计订认讥讨让训议讯记讲"
    "讳讶许讹论讼讽设访诀证评诅识诈诉诊词译试诗诚话诞诡询该详诫诬语误诱诲说诵请诸诺读诽课谁调谅谆谈谊谋谍谎谐谒谓谚谜谢谣谤谦谨谬谭谱谴谷豁豆豌象豪豫豹豺貌贝贞负贡财责贤败账货质贩贪贫贬购贮贯贰贱贴"
    "贵贸费贺贼贾贿赁赂赃资赊赋赌赎赏赐赔赖赘赚赛赞赠赡赢赤赦赫走赴赵赶起趁超越趋趟趣足趴趾跃跋跌跑跛距跟跨跪路跳践跷跺踊踏踢踩踪踱蹂蹄蹈蹋蹦蹬蹭蹲躁躏身躬躯躲躺车轧轨轩转轮软轰轴轻载轿较辅辆辈辉辐"
    "辑输辕辖辙辛辜辞辟辣辨辩辫辰辱边辽达迁迂迄迅过迈迎运近返还这进远违连迟迫述迷迹追退送适逃逆选逊透逐递途逗通逛逝逞速造逢逮逸逻逼逾遂遇遍遏道遗遣遥遭遮遵避邀邑邓邢那邦邪邮邻郁郊郎郑部郭都鄙酌配酒"
    "酗酝酣酥酪酬酱酵酷酸酿醇醉醋醒采释里重野量金鉴针钉钓钙钝钞钟钠钢钥钦钧钩钮钱钳钻钾铁铃铅铆铐铛铜铝铡铣铭铲银铸铺链销锁锄锅锈锉锋锌锐错锚锡锣锤锥锦锨锭键锯锰锹锻镀镇镊镐镜镣镰镶长门闪闭问闯闰闲"
    "间闷闸闹闺闻闽阀阁阅阎阐阔队阱防阳阴阵阶阻阿附际陆陈陋陌降限陕陡院除陨险陪陵陶陷隅隆随隐隔隘隙障隧隶难雀雁雄雅集雇雌雏雕雨雪雳零雷雹雾需震霉霍霎霜霞露霸霹青靖静非靠靡面革靴靶鞋鞍鞠鞭韧韩韭音韵"
    "页顶顷项顺须顽顾顿颁颂预颅领颇颈颊频颓颖颗题颜额颠颤风飒飘飞食餐饥饭饮饰饱饲饵饶饺饼饿馁馅馆馋馍馏馒首香马驮驯驰驱驳驴驶驹驻驼驾骂骄骆骇验骏骑骗骚骡骤骨髓高鬓鬼魁魂魄魏魔鱼鲁鲜鲤鲫鲸鳄鳍鳖鳞鸟"
    "鸠鸡鸣鸥鸦鸭鸯鸳鸵鸽鸿鹃鹅鹉鹊鹏鹤鹦鹰鹿麦麸麻黄黍黎黑黔默鼎鼓鼠鼻齐齿龄龙龟"
)

@dataclass(frozen=True)
class VoicePipelineConfig:
    """语音流水线的设备输出约束，保持和固件播放格式一致。"""

    target_audio_format: str = "pcm_s16le"
    target_sample_rate: int = 16000
    target_channels: int = 1
    target_gain_db: int = 0
    min_sentence_chars: int = 10
    max_sentence_chars: int = 20
    warmup_user_text: str = "用户已唤醒，请给一句简短问候。"


@dataclass(frozen=True)
class PipelineAudioChunk:
    """一段可播放 PCM 和它对应的文本，是 VoicePipeline 的最小音频 SDU。"""

    kind: str
    text: str
    chunk_index: int
    pcm_bytes: bytes
    audio_format: str
    sample_rate: int
    channels: int
    bits_per_sample: int
    duration_ms: int | None = None


ChunkSender = Callable[[PipelineAudioChunk], Awaitable[None]]


class PipelineError(Exception):
    def __init__(self, code: str, message: str) -> None:
        super().__init__(message)
        self.code = code
        self.message = message


def _is_noise_transcript(transcript: str) -> bool:
    """过滤 ASR 把咳嗽、语气声或单字符噪声误识别成文本的情况。"""
    normalized = "".join(
        ch for ch in transcript.casefold() if ch not in _NOISE_TRANSCRIPT_PUNCTUATION
    )
    if not normalized:
        return False
    if normalized in _NOISE_ASCII_TEXTS:
        return True
    if len(normalized) == 1 and normalized.isascii() and normalized.isalpha():
        return True
    return all(ch in _NOISE_FILLER_CHARS for ch in normalized)


class VoicePipeline:
    """串行编排 ASR、Agent stream 和 TTS，生成 chunk 后立即交给上层发送。"""

    def __init__(
        self,
        *,
        asr_client: AsrClient,
        agent_client: AgentClient,
        tts_client: TtsClient,
        config: VoicePipelineConfig | None = None,
    ) -> None:
        self._asr_client = asr_client
        self._agent_client = agent_client
        self._tts_client = tts_client
        self._config = config or VoicePipelineConfig()
        self._cancel_requested = False

    def set_cancel_requested(self, cancel_requested: bool = True) -> None:
        self._cancel_requested = cancel_requested

    async def transcribe_audio(self, audio: AudioTurnInput) -> str:
        try:
            asr_result = await self._asr_client.transcribe(self._build_asr_request(audio))
        except asyncio.CancelledError:
            raise
        except AsrError as exc:
            code = ASR_PROVIDER_BUSY if exc.code == ASR_PROVIDER_BUSY else "asr_failed"
            raise PipelineError(code, exc.message) from exc
        except Exception as exc:
            raise PipelineError("internal_error", str(exc)) from exc

        transcript = asr_result.transcript.strip()
        if not transcript:
            raise PipelineError("audio_empty_transcript", "ASR returned empty transcript")
        if _is_noise_transcript(transcript):
            raise PipelineError("audio_noise_transcript", "ASR returned only noise transcript")
        return transcript

    async def run_text_turn(
        self,
        *,
        device_id: str,
        session_id: str,
        agent_session_key: str,
        user_text: str,
        kind: str,
        send_chunk: ChunkSender,
        turn_id: str | None = None,
        trace_id: str | None = None,
        agent_hint: str | None = None,
    ) -> None:
        try:
            self._cancel_requested = False
            turn_started = time.monotonic()
            first_delta_logged = False
            request = self._build_agent_request(
                user_text=user_text,
                device_id=device_id,
                session_id=session_id,
                agent_session_key=agent_session_key,
                turn_id=turn_id,
                trace_id=trace_id,
                agent_hint=agent_hint,
            )
            sentence_chars: list[str] = []
            emitted_chunks = 0

            # Agent delta 粒度不稳定；句子一旦 ready 就立刻 TTS，不等待 full_text。
            _LOG.info(
                "voice pipeline agent start session=%s turn=%s kind=%s text_len=%s hint=%s",
                session_id,
                turn_id,
                kind,
                len(user_text),
                bool(agent_hint),
            )
            async for agent_event in self._agent_client.stream(request):
                self._raise_if_cancelled()
                if agent_event.event_type == "delta":
                    delta = agent_event.delta or ""
                    if delta and not first_delta_logged:
                        first_delta_logged = True
                        _LOG.info(
                            "voice pipeline agent first_delta session=%s turn=%s elapsed_ms=%s provider_first_token_ms=%s delta_len=%s",
                            session_id,
                            turn_id,
                            _elapsed_ms(turn_started),
                            agent_event.raw.get("first_token_ms"),
                            len(delta),
                        )
                    sentences = self._sentences_from_delta(delta, sentence_chars)
                elif agent_event.event_type == "done":
                    diagnostics = agent_event.provider_info.raw.get("diagnostics", {}) if agent_event.provider_info else {}
                    timing = agent_event.timing
                    _LOG.info(
                        "voice pipeline agent done session=%s turn=%s elapsed_ms=%s provider_latency_ms=%s first_token_ms=%s http_ttfb_ms=%s http_total_ms=%s full_text_len=%s",
                        session_id,
                        turn_id,
                        _elapsed_ms(turn_started),
                        timing.provider_latency_ms if timing else None,
                        timing.first_token_ms if timing else None,
                        diagnostics.get("agent_http_ttfb_ms"),
                        diagnostics.get("agent_http_total_ms"),
                        len(agent_event.full_text or ""),
                    )
                    sentence = self._flush_sentence(sentence_chars)
                    sentences = [sentence] if sentence else []
                else:
                    continue

                for sentence in sentences:
                    self._raise_if_cancelled()
                    emitted_chunks += 1
                    _LOG.info(
                        "voice pipeline sentence ready session=%s turn=%s chunk_index=%s elapsed_ms=%s text_len=%s text=%s",
                        session_id,
                        turn_id,
                        emitted_chunks,
                        _elapsed_ms(turn_started),
                        len(sentence),
                        sentence,
                    )
                    chunk = await self._synthesize_sentence_to_pcm(
                        device_id=device_id,
                        session_id=session_id,
                        turn_id=turn_id,
                        trace_id=trace_id,
                        text=sentence,
                        kind=kind,
                        chunk_index=emitted_chunks,
                    )
                    self._raise_if_cancelled()
                    await send_chunk(chunk)

            if emitted_chunks == 0:
                raise PipelineError("agent_empty_reply", "Agent returned empty reply")
            _LOG.info(
                "voice pipeline turn done session=%s turn=%s elapsed_ms=%s chunks=%s",
                session_id,
                turn_id,
                _elapsed_ms(turn_started),
                emitted_chunks,
            )
        except asyncio.CancelledError:
            raise
        except AgentClientError as exc:
            raise PipelineError("agent_failed", exc.message) from exc
        except PipelineError:
            raise
        except Exception as exc:
            raise PipelineError("internal_error", str(exc)) from exc

    async def run_wake_turn(
        self,
        *,
        device_id: str,
        session_id: str,
        agent_session_key: str,
        trace_id: str | None = None,
        send_chunk: ChunkSender,
    ) -> None:
        await self.run_text_turn(
            device_id=device_id,
            session_id=session_id,
            agent_session_key=agent_session_key,
            turn_id=None,
            trace_id=trace_id,
            user_text=self._config.warmup_user_text,
            kind="wake_greeting",
            agent_hint="用户刚刚唤醒设备，请用一句简短问候回应。",
            send_chunk=send_chunk,
        )

    def _build_asr_request(self, audio: AudioTurnInput) -> AsrRequest:
        upload = audio.upload
        return AsrRequest(
            metadata=AsrAudioMetadata(
                audio_format=upload.audio_format,
                sample_rate=upload.sample_rate,
                channels=upload.channels,
                bits_per_sample=upload.bits_per_sample,
                duration_ms=upload.duration_ms,
                bytes_len=upload.actual_bytes if upload.actual_bytes is not None else len(audio.audio),
            ),
            audio_bytes=audio.audio,
            trace_id=audio.trace_id,
        )

    def _build_agent_request(
        self,
        *,
        user_text: str,
        device_id: str,
        session_id: str,
        agent_session_key: str,
        turn_id: str | None,
        trace_id: str | None,
        agent_hint: str | None = None,
    ) -> AgentRequest:
        return AgentRequest(
            user_text=user_text,
            metadata=AgentRequestMetadata(
                device_id=device_id,
                session_id=session_id,
                turn_id=turn_id,
                agent_session_key=agent_session_key,
                trace_id=trace_id,
            ),
            agent_hint=self._build_agent_hint(agent_hint),
        )

    def _build_agent_hint(self, agent_hint: str | None) -> str:
        # 业务 hint 和短句输出约束都走 AgentRequest，避免 provider client 感知设备 UI 细节。
        if agent_hint and agent_hint.strip():
            return f"{agent_hint.strip()}\n{_SHORT_REPLY_HINT}"
        return _SHORT_REPLY_HINT

    def _sentences_from_delta(self, delta: str, sentence_chars: list[str]) -> list[str]:
        sentences: list[str] = []
        for char in delta:
            if self._is_common_display_char(char):
                sentence_chars.append(char)
            if self._is_sentence_ready(sentence_chars, char):
                sentence = self._flush_sentence(sentence_chars)
                if sentence:
                    sentences.append(sentence)
        return sentences

    def _is_sentence_ready(self, sentence_chars: list[str], latest_char: str) -> bool:
        text_len = len("".join(sentence_chars).strip())
        return latest_char in _SENTENCE_PUNCTUATION and text_len > 0

    def _flush_sentence(self, sentence_chars: list[str]) -> str | None:
        sentence = "".join(sentence_chars).strip()
        sentence_chars.clear()
        return sentence or None

    @staticmethod
    def _is_common_display_char(char: str) -> bool:
        # 过滤边界按 AI Footer 字库来：常用汉字、0x20-0x7F 和额外中文标点可进入 TTS。
        if "\u4e00" <= char <= "\u9fff":
            return char in _SENTENCE_CHARS
        if 0x20 <= ord(char) <= 0x7F:
            return True
        return char in _DISPLAY_EXTRA_CHARS

    def _raise_if_cancelled(self) -> None:
        if self._cancel_requested:
            raise PipelineError("turn_cancelled", "Voice pipeline turn was cancelled")

    async def _synthesize_sentence_to_pcm(
        self,
        *,
        device_id: str,
        session_id: str,
        turn_id: str | None,
        trace_id: str | None,
        text: str,
        kind: str,
        chunk_index: int,
    ) -> PipelineAudioChunk:
        # 阶段 1：请求 provider 生成原始音频，TTS client 不知道设备 PCM 协议。
        tts_started = time.monotonic()
        _LOG.info(
            "voice pipeline tts start session=%s turn=%s chunk_index=%s text_len=%s text=%s",
            session_id,
            turn_id,
            chunk_index,
            len(text),
            text,
        )
        try:
            tts_result = await self._tts_client.synthesize(
                TtsRequest(
                    text=text,
                    voice=TtsVoiceConfig(),
                    output=TtsOutputConfig(mode="bytes", preferred_format="wav"),
                    trace_id=trace_id,
                    metadata=TtsRequestMetadata(
                        session_id=session_id,
                        turn_id=turn_id,
                        device_id=device_id,
                        text_len=len(text),
                    ),
                )
            )
        except TtsError as exc:
            code = TTS_PROVIDER_BUSY if exc.code == TTS_PROVIDER_BUSY else "tts_failed"
            raise PipelineError(code, exc.message) from exc
        _LOG.info(
            "voice pipeline tts done session=%s turn=%s chunk_index=%s elapsed_ms=%s provider=%s provider_latency_ms=%s queue_wait_ms=%s bytes_len=%s format=%s",
            session_id,
            turn_id,
            chunk_index,
            _elapsed_ms(tts_started),
            tts_result.provider_info.provider,
            tts_result.timing.provider_latency_ms,
            tts_result.provider_info.raw.get("queue_wait_ms"),
            len(tts_result.audio.bytes_data or b""),
            tts_result.audio.format,
        )

        # 阶段 2：统一转为设备可播 PCM。
        normalize_started = time.monotonic()
        try:
            normalized = normalize_tts_audio(
                tts_result.audio,
                target_format=self._config.target_audio_format,
                target_sample_rate=self._config.target_sample_rate,
                target_channels=self._config.target_channels,
                gain_db=self._config.target_gain_db,
            )
        except Exception as exc:
            raise PipelineError("audio_normalize_failed", str(exc)) from exc
        _LOG.info(
            "voice pipeline normalize done session=%s turn=%s chunk_index=%s elapsed_ms=%s pcm_len=%s duration_ms=%s",
            session_id,
            turn_id,
            chunk_index,
            _elapsed_ms(normalize_started),
            len(normalized.bytes_data),
            normalized.duration_ms,
        )

        return PipelineAudioChunk(
            kind=kind,
            text=text,
            chunk_index=chunk_index,
            pcm_bytes=normalized.bytes_data,
            audio_format=normalized.format,
            sample_rate=normalized.sample_rate,
            channels=normalized.channels,
            bits_per_sample=normalized.bit_depth,
            duration_ms=normalized.duration_ms,
        )
