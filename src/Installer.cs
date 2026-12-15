using System;
using System.IO;
using System.Diagnostics;
using System.Security.Cryptography;
using System.Windows.Forms;
using System.Linq;

static class Installer {
    static readonly string[] Packages={"I_SYSTEM.pkg","I_PH3.pkg"};
    static string root,data,cache,manifest;
    const string Title="Reverie · DualSense";
    static string Digest(string file) {
        if(!File.Exists(file))return "-";
        using(var sha=SHA256.Create())
        using(var stream=File.OpenRead(file))
            return BitConverter.ToString(sha.ComputeHash(stream)).Replace("-","");
    }
    static void Check(bool test,string message) {
        if(!test)throw new IOException(message);
    }
    static string InGame(int i){return Path.Combine(data,Packages[i]);}
    static void CheckFile(string file,string expected) {
        Check(Digest(file)==expected,"Файл изменился. Установка остановлена. Сохраните текущую версию и проверьте файл "+file);
    }
    static void Swap(string source,string target,string from,string to) {
        CheckFile(target,from);
        if(to==from)return;
        if(to=="-"){File.Delete(target);return;}
        string temp=target+"."+Guid.NewGuid().ToString("N")+".tmp";
        File.Copy(source,temp,false);
        try {
            CheckFile(temp,to);
            CheckFile(target,from);
            if(from=="-")File.Move(temp,target);
            else File.Replace(temp,target,null);
        } finally {if(File.Exists(temp))File.Delete(temp);}
    }
    static void Remove() {
        string[] state=File.ReadAllLines(manifest);
        Guid id;
        Check(state.Length==5 && Guid.TryParseExact(state[0],"N",out id),"Повреждён файл резервной копии.");
        string folder=Path.Combine(cache,state[0]);
        // Check both packages before changing either. An interrupted restore can be resumed.
        for(int i=0;i<2;i++) {
            var current=Digest(InGame(i));
            Check(current==state[1+i]||current==state[3+i],"Другой мод изменил "+Packages[i]+". Файлы оставлены на месте.");
            CheckFile(Path.Combine(folder,Packages[i]),state[1+i]);
        }
        for(int i=0;i<2;i++) {
            if(Digest(InGame(i))==state[1+i])continue;
            Swap(Path.Combine(folder,Packages[i]),InGame(i),state[3+i],state[1+i]);
        }
        File.Move(manifest,Path.Combine(folder,"restored.txt"));
    }
    static void Install() {
        Check(!File.Exists(manifest),"Кнопки уже установлены. Для повторной установки сначала восстановите прежние файлы.");
        string id=Guid.NewGuid().ToString("N"),folder=Path.Combine(cache,id);
        string build=Path.Combine(folder,"new");
        Directory.CreateDirectory(build);
        var files=Packages.Select(p=>Path.Combine(build,p)).ToArray();
        string[] state={id,Digest(InGame(0)),Digest(InGame(1)),"",""};
        for(int i=0;i<2;i++)if(state[1+i]!="-") {
            string backup=Path.Combine(folder,Packages[i]);
            File.Copy(InGame(i),backup,false);
            CheckFile(backup,state[1+i]);
        }
        string tool=Path.Combine(AppDomain.CurrentDomain.BaseDirectory,"DualSense","Build-Prompts.exe");
        var options=new ProcessStartInfo(tool,"\""+root+"\" \""+build+"\""){
            UseShellExecute=false,CreateNoWindow=true,RedirectStandardError=true
        };
        try {
            using(var child=Process.Start(options)){
                string error=child.StandardError.ReadToEnd();
                child.WaitForExit();
                Check(child.ExitCode==0,"Не удалось подготовить значки. "+error);
            }
            for(int i=0;i<2;i++){
                state[3+i]=Digest(files[i]);
                Check(state[3+i]!="-","Пакет значков не создан.");
                CheckFile(InGame(i),state[1+i]);
            }
            string record=Path.Combine(folder,"pending.txt");
            File.WriteAllLines(record,state);
            File.Move(record,manifest);
            try {
                for(int i=0;i<2;i++)Swap(files[i],InGame(i),state[1+i],state[3+i]);
            } catch {Remove();throw;}
        } finally {
            foreach(var file in files)if(File.Exists(file))File.Delete(file);
        }
    }
    [STAThread] static int Main(string[] args) {
        bool ui=args.Length==0;
        try {
            Application.EnableVisualStyles();
            Check(ui || (args.Length==2 && (args[0]=="--install"||args[0]=="--remove")),"Use --install or --remove followed by the game directory.");
            root=Path.GetFullPath(ui?AppDomain.CurrentDomain.BaseDirectory:args[1]).TrimEnd('\\');
            data=Path.Combine(root,@"data\asset\D3D11");
            Check(File.Exists(Path.Combine(data,"assets.pka")),"Распакуйте архив в папку игры рядом с папками bin и data.");
            Check(Process.GetProcessesByName("hnk").Length==0,"Сначала закройте игру.");
            cache=Path.Combine(root,"Reverie-DualSense-Backup");
            manifest=Path.Combine(cache,"active.txt");
            bool remove=ui?File.Exists(manifest):args[0]=="--remove";
            string prompt=remove?"Восстановить прежние значки кнопок?":"Установить значки DualSense? Копии исходных файлов останутся в папке Reverie-DualSense-Backup.";
            if(ui&&MessageBox.Show(prompt,Title,MessageBoxButtons.YesNo,MessageBoxIcon.Question)!=DialogResult.Yes)return 0;
            Directory.CreateDirectory(cache);
            using(var guard=File.Open(Path.Combine(cache,"installer.lock"),FileMode.OpenOrCreate,FileAccess.ReadWrite,FileShare.None)) {
                if(remove)Remove();else Install();
            }
            if(ui)MessageBox.Show(remove?"Прежние файлы восстановлены.":"Готово. Выберите подсказки PlayStation в настройках игры.",Title);
            return 0;
        }catch(Exception e){
            if(ui)MessageBox.Show(e.Message,Title,MessageBoxButtons.OK,MessageBoxIcon.Error);
            else Console.Error.WriteLine(e.Message);
            return 1;
        }
    }
}