// 大厅界面脚本
// Author wujian
// Email 393817707@qq.com
// Date 2025.11.03

import { _decorator, Component, Label, Node, Sprite, sys, AudioClip, SpriteFrame, Prefab, instantiate , Graphics, UITransform, Color} from 'cc';
import { ResourceLoader } from '../Manager/ResourceLoader';
import { GameManager } from '../Manager/GameManager';
import { Client } from './Client';
const { ccclass, property } = _decorator;

@ccclass('Hall')
export class Hall extends Component {
    @property({ type: Label })
    private labelName: Label = null;

    @property({ type: Label })
    private labelPlayerId: Label = null;

    @property({ type: Label })
    private labelGold: Label = null;

    @property({ type: Label })
    private labelDiamond: Label = null;

    @property({ type: Sprite })
    private spriteHead: Sprite = null;

    @property({ type: Node })
    private gameListSlot: Node = null;

    private gameList: Node = null;

    @property({ type: Node })
    private menu: Node = null;

    @property({ type: Node })
    private popup: Node = null;

    private dlgPersonalCenter: Node = null;

    private dlgBank: Node = null;

    private dlgShop: Node = null;

    private dlgSetting: Node = null;

    private dlgEmail: Node = null;

    private dlgService: Node = null;

    private playerInfoTime: number = 0;

    start() {
        this.playBackgroundMusic();
        this.loadGameList();
        // 2026-09-29 P1修复：进大厅拉取资产，否则首登金币/钻石显示0/0
        GameManager.Instance.getCapital();
        // 2026-09-29 启用资产显示
        // this.hideCommercialUI();
    }
    
    private hideCommercialUI() {
        // 隐藏金币显示
        if (this.labelGold && this.labelGold.node) {
            this.labelGold.node.active = false;
        }
        // 隐藏钻石显示
        if (this.labelDiamond && this.labelDiamond.node) {
            this.labelDiamond.node.active = false;
        }
    }

    update(deltaTime: number) {
        if (GameManager.Instance.PlayerInfoTime === 0) return;
        if (GameManager.Instance.PlayerInfoTime > this.playerInfoTime) {
            this.updatePlayerInfo();
        }
    }

    public playBackgroundMusic() {
        ResourceLoader.Instance.loadAsset("Hall", "bg_hall", AudioClip, (clip: AudioClip) => {
            Client.Instance.playBackgroundMusic(clip);
        });
    }

    private loadGameList() {
        ResourceLoader.Instance.loadAsset("GameList", "GameList", Prefab, (gameList: Prefab) => {
            this.gameList = instantiate(gameList);
            this.gameList.parent = this.gameListSlot;
        });
    }

    private updatePlayerInfo() {
        this.playerInfoTime = sys.now();
        this.labelName.string = GameManager.Instance.NickName;
        this.labelPlayerId.string = GameManager.Instance.PlayerId;
        this.labelGold.string = GameManager.Instance.Gold.toString();
        this.labelDiamond.string = GameManager.Instance.Diamond.toString();
        if (!GameManager.Instance.Avatar) return;
        GameManager.Instance.loadSpriteFrame(GameManager.Instance.Avatar, (spriteFrame: SpriteFrame) => {
            this.spriteHead.spriteFrame = spriteFrame;
        });
    }

    public onHeadClicked() {
        if (this.dlgPersonalCenter) {
            this.dlgPersonalCenter.active = true;
            return;
        }
        ResourceLoader.Instance.loadAsset("PersonalCenter", "DlgPersonalCenter", Prefab, (prefab: Prefab) => {
            this.dlgPersonalCenter = instantiate(prefab);
            this.dlgPersonalCenter.parent = this.popup;
        });
    }

    public onBankClicked() {
        // 银行功能已去除
        Client.Instance.showPromptTip("该功能已关闭", 2.0);
    }

    public onShopClicked() {
        // 2026-09-29 启用商城（金币购买钻石）
        if (this.dlgShop) {
            this.dlgShop.active = true;
            return;
        }
        ResourceLoader.Instance.loadAsset("Shop", "DlgShop", Prefab, (prefab: Prefab) => {
            if (!prefab) return;
            let node: Node = instantiate(prefab);
            this.node.addChild(node);
            this.dlgShop = node;
            this.buildShopItems(node);
        });
    }

    private buildShopItems(shopNode: Node): void {
        // 2026-09-29 商城道具区：仿钻石货架蓝卡样式，3+2两行布局（14:37 zhou反馈：避开重叠/复用视觉）
        // 可调参数：区块Y=-345，格宽170/高104——真机不对改这三个数即可
        // 2026-09-29 P2③：下移45px+收紧标题，与礼包区第二行购买按钮拉开间距（原-300/+58时仅12px且重叠）
        let box: Node = new Node('ShopItems');
        box.setPosition(0, -345, 0);
        shopNode.addChild(box);
        let divider: Node = new Node('d');
        divider.setPosition(0, 50, 0);
        box.addChild(divider);
        let dg: Graphics = divider.addComponent(Graphics);
        dg.lineWidth = 2;
        dg.strokeColor = new Color(120, 160, 220, 140);
        dg.moveTo(-330, 0);
        dg.lineTo(330, 0);
        dg.stroke();
        let t: Node = new Node('t');
        t.setPosition(0, 24, 0);
        box.addChild(t);
        let tl: Label = t.addComponent(Label);
        tl.string = "道具";
        tl.fontSize = 26;
        tl.color = new Color(255, 228, 120, 255);
        const items = [
            { type: 1, name: '四季花开', price: 200 },
            { type: 2, name: '闯王来了', price: 50 },
            { type: 3, name: '开卷有益', price: 50 },
            { type: 4, name: '虎躯一震', price: 50 },
            { type: 5, name: '盲盒', price: 100 }
        ];
        const COLS: number = 3;
        const COL_W: number = 170;
        const ROW_H: number = 104;
        const CELL_W: number = 150;
        const CELL_H: number = 88;
        for (let i: number = 0; i < items.length; i++) {
            let item = items[i];
            let row: number = Math.floor(i / COLS);
            let col: number = i % COLS;
            let rowCount: number = (row === 0) ? Math.min(items.length, COLS) : (items.length - COLS);
            let x: number = (col - (rowCount - 1) / 2) * COL_W;
            let y: number = -row * ROW_H;
            let cell: Node = new Node('i' + item.type);
            cell.setPosition(x, y, 0);
            box.addChild(cell);
            cell.addComponent(UITransform).setContentSize(CELL_W, CELL_H);
            let cg: Graphics = cell.addComponent(Graphics);
            cg.fillColor = new Color(38, 70, 130, 235);
            cg.roundRect(-CELL_W / 2, -CELL_H / 2, CELL_W, CELL_H, 8);
            cg.fill();
            cg.lineWidth = 2;
            cg.strokeColor = new Color(90, 140, 210, 255);
            cg.roundRect(-CELL_W / 2, -CELL_H / 2, CELL_W, CELL_H, 8);
            cg.stroke();
            let n: Node = new Node('n');
            n.setPosition(0, 26, 0);
            cell.addChild(n);
            let nl: Label = n.addComponent(Label);
            nl.string = item.name;
            nl.fontSize = 22;
            nl.color = new Color(255, 255, 255, 255);
            let p: Node = new Node('p');
            p.setPosition(0, 0, 0);
            cell.addChild(p);
            let pl: Label = p.addComponent(Label);
            pl.string = item.price + '钻';
            pl.fontSize = 18;
            pl.color = new Color(180, 220, 255, 255);
            let b: Node = new Node('b');
            b.setPosition(0, -30, 0);
            cell.addChild(b);
            b.addComponent(UITransform).setContentSize(84, 24);
            let bg: Graphics = b.addComponent(Graphics);
            bg.fillColor = new Color(230, 140, 50, 255);
            bg.roundRect(-42, -12, 84, 24, 6);
            bg.fill();
            let u: Node = new Node('u');
            b.addChild(u);
            let ul: Label = u.addComponent(Label);
            ul.string = '购买';
            ul.fontSize = 18;
            ul.color = new Color(255, 255, 255, 255);
            b.on(Node.EventType.TOUCH_END, () => {
                GameManager.Instance.authPost("/player/item/buy", { type: item.type }).then((dto) => {
                    if (dto && dto.code === '00000000') {
                        Client.Instance.showPromptTip("已购买【" + (dto.itemName || item.name) + "】", 2.0);
                        GameManager.Instance.getCapital();	// 2026-09-30 修复：响应不带余额，重新拉取刷新显示
                    } else {
                        Client.Instance.showPromptTip("购买失败: " + (dto ? dto.msg : "网络错误"), 3.0);
                    }
                }).catch(() => {
                    Client.Instance.showPromptTip("购买失败，请检查网络", 3.0);
                });
            }, this);
        }
    }

    public onUpClicked() {
        if (!this.menu) return;
        this.menu.active = true;
    }

    public onMailClicked() {
        if (this.dlgEmail) {
            this.dlgEmail.active = true;
            return;
        }
        ResourceLoader.Instance.loadAsset("Dialog", "DlgEmail", Prefab, (prefab: Prefab) => {
            this.dlgEmail = instantiate(prefab);
            this.dlgEmail.parent = this.popup;
        });
    }

    public onMenuBlankClicked() {
        if (!this.menu) return;
        this.menu.active = false;
    }

    public onSettingClicked() {
        if (this.menu) {
            this.menu.active = false;
        }
        if (this.dlgSetting) {
            this.dlgSetting.active = true;
            return;
        }
        ResourceLoader.Instance.loadAsset("Setting", "DlgSetting", Prefab, (prefab: Prefab) => {
            this.dlgSetting = instantiate(prefab);
            this.dlgSetting.parent = this.popup;
        });
    }

    public onShareClicked() {
        if (this.menu) {
            this.menu.active = false;
        }
        Client.Instance.showPromptTip("未实现", 2.0);
    }

    public onServiceClicked() {
        if (this.menu) {
            this.menu.active = false;
        }
        if (this.dlgService) {
            this.dlgService.active = true;
            return;
        }
        ResourceLoader.Instance.loadAsset("Dialog", "DlgService", Prefab, (prefab: Prefab) => {
            this.dlgService = instantiate(prefab);
            this.dlgService.parent = this.popup;
        });
    }
}

