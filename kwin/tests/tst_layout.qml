import QtQuick
import QtTest
import org.kde.kwin
TestCase {
    name: "DesktopLayout"
    property Component fakeWindow: Component {
        QtObject {
            property bool active: true
            property bool skipSwitcher: false
            property bool moveable: true
            property bool resizeable: true
            property bool keepBelow: false
            property size minSize: Qt.size(150,100)
            property bool normalWindow: true
            property string resourceClass: ""
            property string captionNormal: ""
            property bool skipTaskbar: false
            property bool deleted: false
            property bool minimized: false
            property bool onAllDesktops: false
            property bool move: false
            property bool resize: false
            property bool fullScreen: false
            property int maximizeMode: 0
            property int output: 1
            property var desktops: [1]
            property var tile: null
            property rect frameGeometry
            signal closed()
            signal interactiveMoveResizeFinished()
        }
    }
    function cleanup() {
        Workspace.stackingOrder = []
        Workspace.desktops = []
        Workspace.activeWindow = null
        Workspace.raised = 0
        Workspace.cursorPos = Qt.point(0,0)
        wait(2)
    }

    function test_project_desktops() {
        // 1. 加载脚本时记录现有项目，窗口被强退时无需收到项目保存事件。
        const first = {id: "first"}
        const second = {id: "second"}
        Workspace.desktops = [second, first]
        const idea = createTemporaryObject(fakeWindow, this, {
            resourceClass: "jetbrains-idea", captionNormal: "后台 – Demo.java", desktops: [second]
        })
        Workspace.stackingOrder = [idea]
        const component = Qt.createComponent("../package/contents/ui/main.qml")
        compare(component.status, Component.Ready, component.errorString())
        const script = createTemporaryObject(component, this)
        compare(idea.desktops, [second])
        idea.closed()
        Workspace.stackingOrder = []

        // 2. 延迟出现的项目标题也能匹配，占位标题期桌面变动不取消恢复，换文件和手动移动后以新桌面为准。
        const reopened = createTemporaryObject(fakeWindow, this, {
            resourceClass: "jetbrains-idea", captionNormal: "IntelliJ IDEA", desktops: [first]
        })
        Workspace.stackingOrder = [reopened]
        Workspace.windowAdded(reopened)
        compare(reopened.desktops, [first])
        reopened.desktops = [first]
        reopened.captionNormal = "后台 – Main.java"
        compare(reopened.desktops, [second])
        reopened.desktops = [first]
        reopened.captionNormal = "后台 – Next.java"
        compare(reopened.desktops, [first])
        reopened.closed()
        Workspace.stackingOrder = []

        // 3. 再次重开时按最近一次移动恢复，不同产品和浏览器的相同标题互不影响。
        for (const app of ["jetbrains-pycharm", "google-chrome", "jetbrains-idea"]) {
            const win = createTemporaryObject(fakeWindow, this, {
                resourceClass: app, captionNormal: "后台", desktops: [second]
            })
            Workspace.stackingOrder = [win]
            Workspace.windowAdded(win)
            compare(win.desktops, app === "jetbrains-idea" ? [first] : [second])
            win.closed()
            Workspace.stackingOrder = []
        }
    }

    function test_transfer() {
        const win = fakeWindow.createObject(this,{maximizeMode:3})
        Workspace.activeWindow = win
        Workspace.stackingOrder = [win]
        const component = Qt.createComponent("../package/contents/ui/main.qml")
        compare(component.status, Component.Ready, component.errorString())
        const script = component.createObject(this)
        const cross = script.cross
        cross.dbusglobalShortcutPressed("kwin","Window to Next Screen",0)
        win.desktops = [2]
        compare(win.desktops,[2,1])
        win.output = 2
        compare(win.desktops,[2])
        compare(cross.centerPointer.calls,1)
        compare(Workspace.raised,1)
        tryCompare(cross,"raised",null)
        cross.deadline.interval = 60
        cross.dbusglobalShortcutPressed("kwin","Window to Previous Screen",0)
        win.desktops = [1]
        compare(win.desktops,[1,2])
        tryCompare(win,"desktops",[2])
        compare(cross.centerPointer.calls,1)
        script.destroy()
    }

    function test_covered_after_crossing() {
        const geometry = Qt.rect(1100,100,460,300)
        const win = fakeWindow.createObject(this,{frameGeometry:geometry,desktops:[2]})
        const above = fakeWindow.createObject(this,{frameGeometry:geometry,output:2,desktops:[2]})
        Workspace.activeWindow = win
        Workspace.stackingOrder = [win,above]
        const component = Qt.createComponent("../package/contents/ui/main.qml")
        compare(component.status, Component.Ready, component.errorString())
        const script = component.createObject(this)
        win.output = 2
        compare(Workspace.raised,1)
        script.cross.dbusglobalShortcutPressed("kwin","Window to Next Screen",0)
        compare(script.cross.centerPointer.calls,1)
        tryCompare(Workspace,"raised",2)
        Workspace.activeWindow = above
        tryCompare(script.cross, "raised", null)
        wait(200)
        compare(Workspace.raised,2)
        script.destroy()
    }

    function test_dont_override_user_desktops() {
        const win = fakeWindow.createObject(this,{maximizeMode:3})
        Workspace.activeWindow = win
        Workspace.stackingOrder = [win]
        const component = Qt.createComponent("../package/contents/ui/main.qml")
        compare(component.status, Component.Ready, component.errorString())
        const script = component.createObject(this)
        script.cross.dbusglobalShortcutPressed("kwin","Window to Next Screen",0)
        win.desktops = [2]
        compare(win.desktops,[2,1])
        win.desktops = [2,3]
        win.output = 2
        compare(win.desktops,[2,3])
        script.destroy()
    }

    function test_restore() {
        const win = fakeWindow.createObject(this,{frameGeometry:Qt.rect(12,40,988,605)})
        Workspace.stackingOrder = [win]
        const component = Qt.createComponent("../package/contents/ui/main.qml")
        compare(component.status, Component.Ready, component.errorString())
        const script = component.createObject(this)
        tryCompare(win, "frameGeometry",Qt.rect(6,40,988,605))
        win.frameGeometry = Qt.rect(120,40,388,205)
        wait(250)
        compare(win.frameGeometry,Qt.rect(120,40,388,205))
        script.destroy()
    }

    function test_layout() {
        const tree = Qt.createQmlObject("import QtQuick; QtObject { property int padding: 0 }", this)
        const left = fakeWindow.createObject(this,{tile:{parent:tree},frameGeometry:Qt.rect(12,50,1259,1538)})
        const right = fakeWindow.createObject(this,{tile:{parent:tree},frameGeometry:Qt.rect(1277,50,1259,1538)})
        Workspace.stackingOrder = [left,right]
        const component = Qt.createComponent("../package/contents/ui/main.qml")
        compare(component.status,Component.Ready,component.errorString())
        const script = component.createObject(this)
        const root = script.tiles
        tryCompare(root,"seams",[{x:1274,y:819,vertical:true,start:50,end:1588}])
        compare(tree.padding,6)
        for (let x = 1000; x < 1272; ++x) Workspace.cursorPos = Qt.point(x,350)
        verify(root.pointerSample.running)
        verify(!root.hint)
        tryVerify(() => !!root.hint)
        const firstHint = root.hint
        compare(firstHint.width,4)
        compare(firstHint.height,42)
        verify(firstHint.length >= 4 && firstHint.length <= 42)
        tryCompare(firstHint,"length",42)
        const internal = fakeWindow.createObject(this,{skipSwitcher:true, frameGeometry:Qt.rect(1272,798,4,42)})
        Workspace.stackingOrder = [left,right,internal]
        Workspace.windowAdded(internal)
        Workspace.windowActivated()
        tryCompare(root.settle,"running",false)
        compare(root.hint, firstHint)
        Workspace.stackingOrder = [left,right]
        Workspace.cursorPos = Qt.point(1272,400)
        tryCompare(root.pointerSample,"running",false)
        compare(root.hint, firstHint)
        Workspace.cursorPos = Qt.point(200,600)
        tryVerify(() => !root.hint)
        right.minimized = true
        tryCompare(root,"seams",[])
        Workspace.cursorPos = Qt.point(1272,350)
        verify(!root.pointerSample.running)
        right.minimized = false
        right.output = 2
        wait(130)
        compare(root.seams.length,0)
        right.output = 1
        left.frameGeometry = Qt.rect(12,50,2512,761)
        right.frameGeometry = Qt.rect(12,817,2512,761)
        tryCompare(root,"seams",[{x:1268,y:814,vertical:false,start:12,end:2524}])
        Workspace.cursorPos = Qt.point(600,814)
        tryVerify(() => !!root.hint)
        compare(root.hint.width,42)
        compare(root.hint.height,4)
        tryCompare(root.hint,"length",42)
        const top = fakeWindow.createObject(this,{frameGeometry:Qt.rect(6,44,2548,1550)})
        Workspace.stackingOrder = [left,right,top]
        Workspace.windowActivated()
        tryCompare(root,"seams",[])
        verify(!root.hint)
        compare(root.settle.running,false)
        script.destroy()
    }
}
