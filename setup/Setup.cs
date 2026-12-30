using System;
using System.Diagnostics;
using System.Drawing;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.NetworkInformation;
using System.Reflection;
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;
using System.Threading.Tasks;
using System.Windows.Forms;
using System.Collections.Generic;
[assembly: AssemblyTitle("FrameUVC · Steam Frame 安装助手")]
[assembly: AssemblyVersion("1.0.0.0")]
[assembly: AssemblyInformationalVersion("1.0.0-rc1")]

internal static class Bridge {
    public const string Version="1.0.0-rc1";
    public static readonly string Root=Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),"FrameUVC","Setup",Version);
    public static string Sha(byte[] bytes) {
        using(var hash=SHA256.Create()) return BitConverter.ToString(hash.ComputeHash(bytes)).Replace("-","").ToLowerInvariant();
    }
    public static void Prepare() {
        Directory.CreateDirectory(Root);
        foreach (var f in Payload.Files) {
            string path=Path.Combine(Root,f.Key);
            if (File.Exists(path) && Sha(File.ReadAllBytes(path))==f.Value) continue;
            using (var data=Assembly.GetExecutingAssembly().GetManifestResourceStream(f.Key))
            using (var bytes=new MemoryStream()) {
                data.CopyTo(bytes);
                byte[] raw=bytes.ToArray();
                if (Sha(raw)!=f.Value) throw new Exception("内置文件校验失败 "+f.Key);
                File.WriteAllBytes(path,raw);
            }
        }
    }
    static string Quote(string text) {
        return "\"" + Regex.Replace(text, "(\\\\*)\"", "$1$1\\\"") + "\"";
    }
    #if SETUP_TEST
    public static Func<string[],string> Mock;
    #endif
    static string Run(int timeout,params string[] args) {
        #if SETUP_TEST
        if(Mock!=null) return Mock(args);
        #endif
        using (var p=new Process()) {
            p.StartInfo=new ProcessStartInfo(Path.Combine(Root,"adb.exe"),string.Join(" ",args.Select(Quote))) {
                WorkingDirectory=Root, UseShellExecute=false, CreateNoWindow=true,
                RedirectStandardOutput=true,RedirectStandardError=true,
                StandardOutputEncoding=Encoding.UTF8,StandardErrorEncoding=Encoding.UTF8
            };
            p.Start();
            var stdout=p.StandardOutput.ReadToEndAsync();
            var stderr=p.StandardError.ReadToEndAsync();
            if(!p.WaitForExit(timeout*1000)) {
                try {p.Kill();} catch {}
                throw new Exception("操作超时，请检查 USB 连接并重新刷新状态。");
            }
            string message=(stdout.Result+"\n"+stderr.Result).Trim();
            if(p.ExitCode!=0) throw new Exception(message.Length>0?message:"ADB 操作失败，请重新连接。");
            return message;
        }
    }
    static string Shell(string serial,string command,int seconds=12) {
        return Run(seconds,"-s",serial,"shell",command);
    }
    const string Check=@"test $(uname -s) = Linux && test $(uname -m) = aarch64 &&
test $(id -un) = steamos && test ""$HOME"" = /home/steamos &&
grep -qx 'ID=steamos' /etc/os-release &&
test -x /opt/steamvr/tools/eyetracking/bin/linuxarm64/eyetracking || exit 45
echo FRAME_OK
export XDG_RUNTIME_DIR=/run/user/$(id -u)
export DBUS_SESSION_BUS_ADDRESS=unix:path=$XDG_RUNTIME_DIR/bus
if grep -Fxq '# FrameUVC managed' ""$HOME/.config/systemd/user/frame-uvc.service"" 2>/dev/null; then
 echo INSTALLED
 printf 'ACTIVE='; head -c 16 ""$HOME/FrameUVC/receiver"" 2>/dev/null; echo
fi
for target in cymple paper; do
 if test ""$target"" = cymple; then old=UVC2Cymple; else old=UVC2Paper; fi
 cfg=""$HOME/FrameUVC/$target.conf""
 if grep -Fxq ""# $old managed"" ""$HOME/.config/systemd/user/uvc2$target.service"" 2>/dev/null; then
    echo HAS_OLD
    test -f ""$cfg"" || cfg=""$HOME/$old/setup.conf""
 fi
 if test -f ""$cfg""; then printf 'CFG_%s=' ""$target""; head -c 100 ""$cfg""; echo; fi
done
if test -f /etc/udev/rules.d/71-frame-uvc.rules; then echo HAS_RULE; fi
printf 'STATE='; systemctl --user is-active frame-uvc.service || true
echo END";
    public static string Info(string serial) {
        string ret=Shell(serial,Check.Replace("\r",""));
        if(!ret.StartsWith("FRAME_OK") || !ret.EndsWith("END")) throw new Exception("设备没有通过 Steam Frame 原生系统检测。");
        return ret;
    }
    public static bool ValidSerial(string serial) {
        return Regex.IsMatch(serial,@"\A[a-zA-Z0-9_][a-zA-Z0-9_.-]{0,125}\z") &&
            !serial.StartsWith("emulator-");
    }
    public static List<string> Scan(out string note) {
        Prepare();
        string text=Run(14,"devices","-l");
        var devices=new List<string>();
        var notes=new List<string>();
        foreach (var line in text.Split('\n')) {
            var fields=Regex.Split(line.Trim(),@"\s+");
            if (fields.Length<2 || !ValidSerial(fields[0])) continue;
            if(fields[1]=="unauthorized") notes.Add("请在头显中允许 USB 调试。");
            if(fields[1]=="offline") notes.Add("调试设备离线，请唤醒头显并重插数据线。");
            if(fields[1]!="device") continue;
            try {Info(fields[0]); devices.Add(fields[0]);}
            catch {notes.Add("已跳过未通过 SteamOS、ARM64 和原生眼追组件检查的设备。");}
        }
        note=string.Join("\r\n",notes);
        return devices;
    }
    public static bool PrivateIp(string ip) {
        IPAddress a;
        if(!IPAddress.TryParse(ip,out a) || ip!=a.ToString()) return false;
        byte[] b=a.GetAddressBytes();
        return b.Length==4 && b[3]!=255 && (b[0]==10 || (b[0]==192 && b[1]==168) ||
            (b[0]==172 && b[1]>=16 && b[1]<=31));
    }
    public static bool CameraId(string id) {return Regex.IsMatch(id,@"\A[0-9a-f]{4}:[0-9a-f]{4}\z");}
    public static string Operate(string serial,string verb,string target,string id,string pc,string format,bool autostart,bool grant,Action<string> log) {
        if(!ValidSerial(serial) || (target!="paper" && target!="cymple") || !Regex.IsMatch(verb,@"\A(install|remove|start|stop|probe|status)\z") ||
           (id!="auto" && !CameraId(id)) || (pc!="auto" && !PrivateIp(pc)) ||
           !Regex.IsMatch(format,@"\A(auto|mjpeg|yuyv|uyvy)\z")) throw new Exception("设备或参数无效。");
        var info=Info(serial);
        if(verb=="install" && grant && !CameraId(id)) throw new Exception("请先填写摄像头 VID:PID。");
        string temp=Shell(serial,"umask 077; mktemp -d /home/steamos/.frame-uvc.XXXXXXXXXX");
        if(!Regex.IsMatch(temp,@"\A/home/steamos/\.frame-uvc\.[A-Za-z0-9]{10}\z")) throw new Exception("创建安装目录失败。");
        try {
            var files=new List<string>{"manage.sh"};
            if(verb=="install") { files.Add("sender"); files.Add("usb-rule.sh"); }
            if(verb=="remove") files.Add("usb-rule.sh");
            log("正在传输并核验安装文件…");
            foreach(string name in files) {
                Run(25,"-s",serial,"push",Path.Combine(Root,name),temp+"/"+name);
                if(!Shell(serial,"sha256sum "+temp+"/"+name).StartsWith(Payload.Files[name]+" "))
                    throw new Exception("传输校验失败 "+name);
            }
            string result="";
            if(verb=="remove" && info.Contains("HAS_RULE")) {
                Shell(serial,"sudo -n bash "+temp+"/usb-rule.sh remove || { echo '请在头显终端运行 sudo bash ~/FrameUVC/usb-rule.sh remove 后重试卸载'; exit 1; }");
            }
            log(verb=="probe"?"正在试拍 5 秒，期间暂停发送…":"正在执行并检查用户服务…");
            result=Shell(serial,"bash "+temp+"/manage.sh "+verb+" "+target+" "+id+" "+pc+" "+format+" "+(autostart?"yes":"no"),38);
            if(verb=="install" && grant) {
                try {
                    Shell(serial,"sudo -n bash "+temp+"/usb-rule.sh "+id);
                    result+="\n权限规则已添加。请拔下摄像头后重新插入。";
                } catch {
                    result+="\n未写入 USB 权限规则。若遇到权限错误，请在头显终端执行后重插摄像头：\nsudo bash ~/FrameUVC/usb-rule.sh "+id;
                }
            }
            if(verb=="install" && !Shell(serial,"sha256sum /home/steamos/FrameUVC/frame-uvc").StartsWith(Payload.Files["sender"]+" "))
                throw new Exception("头显程序校验失败，请重新安装。");
            return result;
        } finally {
            try {Shell(serial,"cd "+temp+" && rm -f -- manage.sh sender usb-rule.sh version receiver config previous service prev.service prev.version.txt prev.cymple.conf prev.paper.conf prev.receiver prev.usb-rule.sh prev.frame-uvc prev.legacy.state && rmdir "+temp);} catch {}
        }
    }
}
internal sealed class Setup : Form {
    static readonly Color Ink=Color.FromArgb(22,40,58), Soft=Color.FromArgb(72,96,114),
        Accent=Color.FromArgb(49,77,177), Pale=Color.FromArgb(231,237,255);
    readonly ComboBox devices=new ComboBox(), format=new ComboBox();
    readonly ComboBox address=new ComboBox();
    readonly TextBox camera=new TextBox(), log=new TextBox();
    readonly CheckBox auto=new CheckBox(), grant=new CheckBox();
    readonly List<Button> commands=new List<Button>();
    Label state, sub;
    Button apply;
    bool busy,installed,infoHasRule,otherInstalled;
    string selected {get {return devices.SelectedItem as string;}}
    static Font Face(float size,bool bold=false) {return new Font("Microsoft YaHei UI",size,bold?FontStyle.Bold:FontStyle.Regular);}
    T Put<T>(T view,int x,int y,int w,int h) where T:Control {
        view.SetBounds(x,y,w,h);
        Controls.Add(view);
        return view;
    }
    Label Caption(string text,int x,int y,int w,int h,float size,Color color,bool bold=false) {
        return Put(new Label{Text=text,Font=Face(size,bold),ForeColor=color,TextAlign=ContentAlignment.MiddleLeft},x,y,w,h);
    }
    Button ActionButton(string title,int x,int y,int w,string code,bool primary=false) {
        var b=Put(new Button{Text=title,Tag=code,FlatStyle=FlatStyle.Flat,Font=Face(10,true),
            BackColor=primary?Accent:Pale, ForeColor=primary?Color.White:code=="remove"?Color.Maroon:Ink,
            Cursor=Cursors.Hand},x,y,w,40);
        b.FlatAppearance.BorderSize=0;
        b.Click+=async delegate {await Execute(code);};
        commands.Add(b);
        return b;
    }
    Button ModeButton(string mode,int x) {
        var button=Put(new Button{Tag=mode,FlatStyle=FlatStyle.Flat,Font=Face(11,true),Cursor=Cursors.Hand},x,213,251,42);
        button.FlatAppearance.BorderSize=0;
        button.Click+=delegate {SelectMode(mode,true);};
        return button;
    }
    public Setup() {
        SuspendLayout();
        Text="Frame UVC Tracking  ·  Steam Frame";
        Font=Face(10);
        ForeColor=Ink;
        BackColor=Color.White;
        FormBorderStyle=FormBorderStyle.FixedSingle;
        MaximizeBox=false;
        StartPosition=FormStartPosition.CenterScreen;
        ClientSize=new Size(744,720);
        AutoScroll=false;
        AutoScaleDimensions=new SizeF(96F,96F);
        AutoScaleMode=AutoScaleMode.Dpi;
        Caption("Frame UVC Tracking",28,16,360,42,20,Ink,true);
        Caption("STEAM FRAME    /    单目嘴捕    1.0 RC1",392,24,331,30,10,Accent,true).TextAlign=ContentAlignment.MiddleRight;
        Caption("在 Steam 设置 → 系统中启用开发者模式，用后脑勺的 USB-C 数据口连接电脑。",30,63,698,28,10,Soft);
        Caption("01    连接头显",30,104,195,28,11,Accent,true);
        state=Caption("等待检测",232,104,484,28,10,Ink,true);
        state.TextAlign=ContentAlignment.MiddleRight;
        devices.DropDownStyle=ComboBoxStyle.DropDownList;
        Put(devices,32,146,534,32);
        devices.SelectionChangeCommitted+=async delegate { await Execute("inspect"); };
        ActionButton("刷新设备",581,139,133,"refresh");
        sub=Caption("只识别原生 Steam Frame。若提示授权，请在头显中允许 USB 调试。",30,181,690,28,9,Soft);
        Caption("02    接收软件",30,220,155,28,11,Accent,true);
        cy=ModeButton("cymple",208);
        pt=ModeButton("paper",463);
        Caption("接收电脑 · 自动发现或指定 IPv4",30,272,260,24,9,Soft);
        Caption("摄像头 VID:PID · 单相机可留空",302,272,243,24,9,Soft);
        Caption("采集格式",556,272,160,24,9,Soft);
        Put(address,32,301,254,32).MaxLength=15;
        LoadAddresses();
        Put(camera,304,301,235,32).MaxLength=9;
        format.DropDownStyle=ComboBoxStyle.DropDownList;
        format.Items.AddRange(new object[]{"自动选择","MJPEG","YUYV","UYVY"});
        Put(format,558,300,156,32).SelectedIndex=0;
        Put(auto,32,338,245,29).Text="登录头显时自动启动";
        auto.Checked=false;
        Put(grant,304,338,406,29).Text="为填写的 USB 摄像头型号设置访问权限";
        hint=Caption("",30,372,690,26,9,Soft);
        apply=ActionButton("安装并启动",32,418,180,"install",true);
        ActionButton("开始",222,418,82,"start");
        ActionButton("停止",314,418,82,"stop");
        ActionButton("试拍 5 秒",406,418,104,"probe");
        ActionButton("日志",520,418,85,"status");
        ActionButton("卸载",615,418,99,"remove");
        Caption("03    操作记录",30,478,236,30,11,Accent,true);
        Caption("仅限可信局域网  ·  视频未加密",402,479,312,26,9,Soft).TextAlign=ContentAlignment.MiddleRight;
        log.Multiline=true; log.ReadOnly=true;
        Put(log,32,516,682,150); log.ScrollBars=ScrollBars.Vertical;
        log.BackColor=Color.FromArgb(243,247,249); log.ForeColor=Ink;
        log.BorderStyle=BorderStyle.None; log.Font=Face(9);
        var footer=Caption("仅处理外接 UVC 嘴部摄像头。眼追由所选软件的官方组件单独管理。",30,666,691,28,9,Soft);
        FormClosing+=delegate(object s,FormClosingEventArgs e) { if(busy && e.CloseReason==CloseReason.UserClosing) {e.Cancel=true; Write("操作中，请稍候再关闭。");} };
        EnableActions();
        Load+=delegate {
            log.Height=footer.Top-log.Top-16;
            AutoScroll=footer.Bottom>ClientSize.Height || apply.Right>ClientSize.Width;
        };
        ResumeLayout(false);
        var screen=Screen.FromControl(this).WorkingArea;
        if(Height>screen.Height || Width>screen.Width)
            Size=new Size(Math.Min(Width+22,screen.Width-16),Math.Min(Height,screen.Height-16));
    }
    void Write(string line) {
        if(InvokeRequired) {BeginInvoke(new Action<string>(Write),line);return;}
        log.AppendText(line.Replace("\r","").Replace("\n","\r\n")+"\r\n");
    }
    void LoadAddresses() {
        address.Items.Clear();
        address.Items.Add("自动发现");
        var interfaces=NetworkInterface.GetAllNetworkInterfaces()
            .Where(n=>n.OperationalStatus==OperationalStatus.Up)
            .OrderBy(n=>Regex.IsMatch(n.Description,"virtual|hyper-v|vpn|tunnel",RegexOptions.IgnoreCase)?1:0);
        foreach(var n in interfaces) foreach(var a in n.GetIPProperties().UnicastAddresses) {
            var ip=a.Address.ToString();
            if(Bridge.PrivateIp(ip) && !address.Items.Contains(ip)) address.Items.Add(ip);
        }
        address.Text="";
        if(address.Items.Count>0) address.SelectedIndex=0;
    }
    string protocol="cymple",active="";
    readonly Dictionary<string,string[]> profiles=new Dictionary<string,string[]>();
    Button cy,pt;
    Label hint;
    static string Title(string key) {return key=="paper"?"PaperTracker":"Cymple";}
    void SelectMode(string key,bool saveDraft) {
        if(saveDraft && protocol==key)return;
        if(saveDraft)profiles[protocol]=new[]{camera.Text,address.Text,format.Text,auto.Checked?"yes":"no"};
        protocol=key;
        string[] values;
        if(!profiles.TryGetValue(key,out values))
            values=new[]{"","自动发现","自动选择","no"};
        camera.Text=values[0];
        address.Text=values[1];
        format.SelectedIndex=Math.Max(0,format.Items.IndexOf(values[2]));
        auto.Checked=values[3]=="yes";
        grant.Checked=false;
        EnableActions();
    }
    void EnableActions() {
        devices.Enabled=!busy && devices.Items.Count>0;
        cy.Enabled=pt.Enabled=camera.Enabled=address.Enabled=format.Enabled=auto.Enabled=grant.Enabled=!busy;
        foreach(var b in commands) b.Enabled=!busy && ((string)b.Tag=="refresh" ||
            (selected!=null && (installed || b==apply) && ((string)b.Tag!="start" || active==protocol)));
        foreach(var b in new[]{cy,pt}) {
            bool chosen=(string)b.Tag==protocol;
            b.Text=(chosen?"✓   ":"")+Title((string)b.Tag);
            b.BackColor=chosen?Ink:Pale;
            b.ForeColor=chosen?Color.White:Ink;
        }
        hint.Text=protocol=="paper"?"等待 PaperTracker 响应后采集。发现多台电脑时请选择固定 IPv4。":
            "自动发现通过 Cymple 心跳启动采集。固定 IPv4 模式会持续发送。";
        apply.BackColor=apply.Enabled?Accent:Pale;
        apply.Text=!installed?"安装并启动":active==protocol?"更新并应用":"切换到 "+Title(protocol);
        UseWaitCursor=busy;
    }
    void Bind(string info,bool reload) {
        installed=info.Contains("\nINSTALLED");
        infoHasRule=info.Contains("HAS_RULE");
        otherInstalled=info.Contains("HAS_OLD");
        active=Regex.Match(info,@"ACTIVE=(paper|cymple)\b").Groups[1].Value;
        string status=Regex.Match(info,@"STATE=([a-z-]+)").Groups[1].Value;
        state.Text=installed?(active==""?"已安装":Title(active))+"  ·  "+(status=="active"?"运行中":status=="activating"?"正在重试":status=="inactive"?"已停止":status):"已连接  ·  未安装";
        sub.Text=installed?"选择接收软件并应用后生效。每次只运行一个嘴捕服务。":otherInstalled?"检测到旧版嘴捕服务。安装前将确认迁移，保留原有文件。":"已确认 SteamOS ARM64。请选择接收软件。";
        if(!reload) return;
        profiles.Clear();
        LoadAddresses();
        foreach(Match m in Regex.Matches(info,@"(?m)^CFG_(cymple|paper)=(auto|[a-fA-F0-9]{4}:[a-fA-F0-9]{4}) (auto|[\d.]+) (auto|mjpeg|yuyv|uyvy) (yes|no)\r?$")) {
            var g=m.Groups;
            profiles[g[1].Value]=new[]{g[2].Value=="auto"?"":g[2].Value,g[3].Value=="auto"?"自动发现":g[3].Value,
                g[4].Value=="auto"?"自动选择":g[4].Value.ToUpperInvariant(),g[5].Value};
        }
        SelectMode(active==""?protocol:active,false);
    }
    public async Task Execute(string op) {
        if(busy)return;
        busy=true; EnableActions();
        string chosen=protocol;
        string id=camera.Text.Trim().ToLowerInvariant(), pc=address.Text.Trim();
        string fmt=new[]{"auto","mjpeg","yuyv","uyvy"}[format.SelectedIndex];
        if(id=="")id="auto"; if(pc=="自动发现")pc="auto";
        bool enable=auto.Checked, rule=grant.Checked;
        try {
            if(op=="refresh") {
                installed=false;
                devices.Items.Clear(); log.Clear();
                state.Text="正在识别 USB 设备…";
                string note=null;
                var list=await Task.Run(()=>Bridge.Scan(out note));
                if(note!="")Write(note);
                foreach(var item in list)devices.Items.Add(item);
                if(list.Count!=1) {
                    state.Text=list.Count==0?"未检测到头显":"请在列表中选择头显";
                    sub.Text=list.Count==0?"请确认开发者模式和数据线，并在头显中允许 USB 调试。":"已连接多台设备，不会自动安装。";
                    if(list.Count==0) Write("未找到可用的 Steam Frame。请确认 Windows 已识别 ADB Interface，重新插拔后点“刷新设备”。");
                    return;
                }
                devices.SelectedIndex=0;
                op="inspect";
            }
            string serial=selected;
            if(serial==null) return;
            if(op=="inspect") {
                installed=false;
                Bind(await Task.Run(()=>Bridge.Info(serial)),true);
                Write("设备检查通过。"+state.Text);
                if(infoHasRule) Write("已检测到本工具的 USB 规则。取消勾选不会移除已设置的规则，卸载时会尝试清除。");
                return;
            }
            if(op=="install" || op=="probe") {
                if(id!="auto" && !Bridge.CameraId(id)) throw new Exception("摄像头编号格式示例 1234:abcd。单相机可留空。");
                if(op=="install" && pc!="auto" && !Bridge.PrivateIp(pc)) throw new Exception("请选择自动发现或输入接收电脑的局域网 IPv4。");
                if(op=="install" && rule && id=="auto") throw new Exception("设置权限前请填写摄像头 VID:PID。");
            } else {id="auto";pc="auto";}
            if(op=="install") {
                string tip="目标软件  "+Title(chosen)+"\n接收电脑  "+(pc=="auto"?"自动发现":pc)+"\n登录自启  "+(enable?"开启":"关闭");
                if(otherInstalled)tip+="\n\n将暂停 UVC2Cymple / UVC2Paper 的旧版嘴捕服务和自启项，卸载时恢复原状态。";
                tip+="\n\n视频与发现报文未加密，请仅在可信网络使用。确认应用并启动吗？";
                if(MessageBox.Show(this,tip,"确认接收设置",MessageBoxButtons.YesNo,MessageBoxIcon.Question)!=DialogResult.Yes)return;
            }
            if(op=="remove" && MessageBox.Show(this,"将移除本工具的程序、配置和 USB 规则，并恢复旧版嘴捕服务安装前的自启和运行状态。继续吗？","确认卸载",MessageBoxButtons.YesNo,MessageBoxIcon.Question)!=DialogResult.Yes)return;
            if(op=="install" && rule && MessageBox.Show(this,"将尝试使用头显上的 sudo 为 "+id+" 型号的 UVC 设备添加持久访问规则，适用于该设备的所有接口。是否继续？","确认 USB 权限",MessageBoxButtons.YesNo,MessageBoxIcon.Question)!=DialogResult.Yes)return;
            string message=await Task.Run(()=>Bridge.Operate(serial,op,chosen,id,pc,fmt,enable,rule,Write));
            Write(message);
            if(message.Contains("Multiple PaperTracker"))Write("检测到多台接收电脑，已暂停。请选择固定 IPv4 并应用。");
            if(message.Contains("Discovery UDP 45454 unavailable"))Write("头显的发现端口不可用。请改选固定 IPv4。");
            Bind(await Task.Run(()=>Bridge.Info(serial)),op=="install" || op=="remove");
            if(op=="install") {
                Write("程序校验完成。请在 "+Title(chosen)+" 的面捕预览中确认画面。");
                if(!message.Contains("AUTOSTART="+(enable?"enabled":"disabled")))
                    Write("登录自启状态与设置不符，请检查上方操作记录。");
            }
            if(message.Contains("No matching UVC")) Write("未找到对应 UVC 相机。若 USB 口仍连接电脑，安装后再接入相机即可。");
            if(message.Contains("Camera open failed") || message.Contains("Permission denied"))
                Write("请检查相机占用和 USB 权限。填写设备编号后可尝试勾选访问权限并更新。");
            if(op=="probe")Write("试拍完成，已恢复此前的运行状态。");

            if(op=="remove")Write("卸载完成。若之前添加了规则，请重插摄像头。");
        } catch(Exception e) {
            Write("操作未完成 · "+e.Message);
            if(e.Message.Contains("Camera open failed") || e.Message.Contains("Permission denied"))
                Write("请关闭其他摄像头应用，检查 VID:PID 和访问权限。");
            if(e.Message.Contains("No matching UVC")) Write("没有匹配的相机，请检查接线和 VID:PID。");
            if(op=="inspect" || op=="refresh") {devices.Items.Clear();installed=false;state.Text="检测未完成，请刷新";}
        } finally { busy=false; EnableActions(); }
    }
    [STAThread] static int Main(string[] args) {
        Application.EnableVisualStyles();
        Application.SetCompatibleTextRenderingDefault(false);
        bool checking=args.Length==1 && args[0]=="--check";
        using(var mutex=new Mutex(false,checking?null:@"Local\FrameUVCSetup")) {
            try { if(!mutex.WaitOne(0)) { MessageBox.Show("安装助手已在运行。");return 2; } } catch(AbandonedMutexException) {}
            using(var app=new Setup()) {
                if(checking) {
                    Bridge.Prepare();
                    if(Bridge.PrivateIp("0.0.0.0") || !Bridge.PrivateIp("192.168.1.5") ||
                       Bridge.ValidSerial("192.168.1.2:5555") || Bridge.CameraId("bad"))return 3;
                    app.Opacity=0; app.ShowInTaskbar=false; app.Show(); app.PerformLayout();
                    app.Bind("FRAME_OK\nINSTALLED\nACTIVE=paper\nCFG_paper=auto 192.168.1.9 auto no\nCFG_cymple=1234:abcd auto yuyv yes\nSTATE=active\nEND",true);
                    if(app.address.Text!="192.168.1.9" || app.protocol!="paper")return 4;
                    app.SelectMode("cymple",true);
                    if(app.address.Text!="自动发现" || app.camera.Text!="1234:abcd" || !app.auto.Checked || app.format.Text!="YUYV")return 5;
                    app.SelectMode("paper",true);
                    if(app.address.Text!="192.168.1.9" || app.auto.Checked)return 6;
                    app.SelectMode("cymple",false);
                    app.Bind("FRAME_OK\nSTATE=inactive\nEND",true);
                    app.state.Text="等待检测";app.sub.Text="只识别原生 Steam Frame。若提示授权，请在头显中允许 USB 调试。";
                    if(app.address.Text!="自动发现")return 6; app.Write("安装助手已就绪。请连接头显后刷新设备。");
                    using(var bmp=new Bitmap(app.Width,app.Height)) {
                        app.DrawToBitmap(bmp,new Rectangle(Point.Empty,app.Size));
                        bmp.Save("setup-preview.png",System.Drawing.Imaging.ImageFormat.Png);
                    }
                    return 0;
                }
                app.Shown+=async delegate {await app.Execute("refresh");};
                Application.Run(app);
            }
        }
        return 0;
    }
}
