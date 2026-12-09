// 登录和注册界面
// Author wujian
// Email 393817707@qq.com
// Date 2025.10.22

import { _decorator, Component, EditBox, Label, Node, Sprite, sys, ImageAsset, Texture2D, SpriteFrame, Toggle, AudioClip } from 'cc';
import { ResourceLoader } from '../Manager/ResourceLoader';
import { AesUtils } from '../Utils/AesUtils';
import { CommonUtils } from '../Utils/CommonUtils';
import { Client } from './Client';
import { GameManager } from '../Manager/GameManager';
const { ccclass, property } = _decorator;

@ccclass('Login')
export class Login extends Component {
    @property({ type: EditBox })
    private editName: EditBox = null;
        
    @property({ type: EditBox })
    private editPassword: EditBox = null;

    @property({ type: EditBox })
    private editCode: EditBox = null;

    @property({ type: Sprite })
    private spriteCode: Sprite = null;

    @property({ type: EditBox })
    private editNicknameReg: EditBox = null;

    @property({ type: EditBox })
    private editNameReg: EditBox = null;
        
    @property({ type: EditBox })
    private editPasswordReg1: EditBox = null;

    @property({ type: EditBox })
    private editPasswordReg2: EditBox = null;

    @property({ type: EditBox })
    private editCodeReg: EditBox = null;

    @property({ type: Sprite })
    private spriteCodeReg: Sprite = null;

    @property({ type: Toggle })
    private toggleMale: Toggle = null;

    @property({ type: Toggle })
    private toggleFemale: Toggle = null;

    @property({ type: Node })
    private loginGroup: Node = null;

    @property({ type: Node })
    private registerGroup: Node = null;

    private uuidCode: string = null;

    private sex: number = 1;

    start() {
        // 2026-09-29 账号模式：有Token直接拉取玩家信息，否则显示登录界面
        if (!CommonUtils.isStringEmpty(GameManager.Instance.Token)) {
            this.getPlayerInfo();
        } else {
            this.showLogin();
        }
        this.playBackgroundMusic();
    }

    update(deltaTime: number) { }
    
    public playBackgroundMusic() {
        ResourceLoader.Instance.loadAsset("Login", "bg_login", AudioClip, (clip: AudioClip) => {
            Client.Instance.playBackgroundMusic(clip);
        });
    }
    
    private getCaptchaCode1() {
        this.getCaptchaCode((spriteFrame: SpriteFrame) => {
            this.spriteCode.spriteFrame = spriteFrame;
        });
    }

    private getCaptchaCode2() {
        this.getCaptchaCode((spriteFrame: SpriteFrame) => {
            this.spriteCodeReg.spriteFrame = spriteFrame;
        });
    }

    private getCaptchaCode(onGetaptchaCode: Function) {
        GameManager.Instance.get('/player/captcha-image').then((dto) => {
            this.uuidCode = dto.uuid;
            let base64Img = "data:image/jpg;base64," + dto.img;
            let image = new Image();
            image.onload = function() {
                let texture = new Texture2D();
                texture.image = new ImageAsset(image);
                let spriteFrame = new SpriteFrame();
                spriteFrame.texture = texture;
                onGetaptchaCode(spriteFrame);
            }
            image.src = base64Img;
        }).catch((err) => {
            console.log("获取验证码失败");
        });
    }

    public onCodeClicked1() {
        this.editCode.string = "";
        this.getCaptchaCode1();
    }

    public onCodeClicked2() {
        this.editCodeReg.string = "";
        this.getCaptchaCode2();
    }

    public onLoginClicked() {
        // 2026-09-29 账号模式：账号密码登录
        if (CommonUtils.isStringEmpty(this.editName.string)) {
            Client.Instance.showPromptTip("请输入账号");
            return;
        }
        if (CommonUtils.isStringEmpty(this.editPassword.string)) {
            Client.Instance.showPromptTip("请输入密码");
            return;
        }
        let loginData = {
            name: AesUtils.encrypt1(this.editName.string),
            password: AesUtils.encrypt1(this.editPassword.string)
        };
        GameManager.Instance.post("/player/login", loginData).then((dto) => {
            if (dto.code === '00000000') {
                GameManager.Instance.Token = dto.token;
                this.getPlayerInfo();
            } else {
                Client.Instance.showPromptDialog("登录失败：" + dto.msg);
            }
        }).catch((err) => {
            console.log("Login error: ", err);
            Client.Instance.showPromptDialog("登录失败，请检查网络");
        });
        return;
        // 以下游客逻辑已废弃（保留原代码块标记）
        if (CommonUtils.isStringEmpty(this.editName.string)) {
            Client.Instance.showPromptTip("请输入昵称");
            return;
        }
        
        // 生成游客ID（如果不存在）
        let guestId = sys.localStorage.getItem('guestId');
        if (!guestId) {
            guestId = 'guest_' + Date.now() + '_' + Math.random().toString(36).substr(2, 9);
            sys.localStorage.setItem('guestId', guestId);
        }
        
        // 保存昵称
        sys.localStorage.setItem('nickname', this.editName.string);
        
        // 设置玩家信息
        GameManager.Instance.PlayerId = guestId;
        GameManager.Instance.NickName = this.editName.string;
        
        // 直接进入游戏（无需服务器验证）
        this.onGuestLoginSucceed();
    }
    
    private showLogin() {
        // 2026-09-29 账号模式：显示账号登录界面
        if (this.loginGroup) {
            this.loginGroup.active = true;
        }
        if (this.registerGroup) {
            this.registerGroup.active = false;
        }
        this.hideCaptcha();
    }

    private hideCaptcha() {
        // 服务端未启用验证码，隐藏验证码相关UI
        // 2026-09-29 P2④：整块隐藏 Code 父节点（原只藏 EditBox/Sprite，"验证码："标签和"点击刷新验证码"提示仍残留）
        if (this.editCode && this.editCode.node && this.editCode.node.parent) this.editCode.node.parent.active = false;
        if (this.editCodeReg && this.editCodeReg.node && this.editCodeReg.node.parent) this.editCodeReg.node.parent.active = false;
    }
    
    private onGuestLoginSucceed() {
        // 游客登录成功，进入大厅
        Client.Instance.onLoginSucceed();
    }
    
    public onRegisterClicked1() {
        this.loginGroup.active = false;
        this.registerGroup.active = true;
        this.hideCaptcha();
    }

    public onRegisterClicked2() {
        if (CommonUtils.isStringEmpty(this.editNicknameReg.string)) {
            Client.Instance.showPromptTip("请输入昵称");
            return;
        }
        if (!CommonUtils.isUsernameValid(this.editNameReg.string)) {
            Client.Instance.showPromptTip("请输入合法用户名，用户名只能包含英文字母、数字、\"_\"及\"-\"，且长度至少为6个字符", 3);
            return;
        }
        if (CommonUtils.isStringEmpty(this.editPasswordReg1.string)) {
            Client.Instance.showPromptTip("请输入密码");
            return;
        }
        if (CommonUtils.isStringEmpty(this.editPasswordReg2.string)) {
            Client.Instance.showPromptTip("请输入确认密码");
            return;
        }
        if (this.editPasswordReg1.string !== this.editPasswordReg2.string) {
            Client.Instance.showPromptTip("两次输入的密码不一致");
            return;
        }
        let errMsg: string = CommonUtils.isPasswordValid(this.editPasswordReg1.string);
        if (!CommonUtils.isStringEmpty(errMsg)) {
            Client.Instance.showPromptTip(errMsg);
            return;
        }
        let data = {
            nickname: this.editNicknameReg.string,
            name: AesUtils.encrypt1(this.editNameReg.string),
            password: AesUtils.encrypt1(this.editPasswordReg1.string),
            sex: this.sex
        };
        GameManager.Instance.post("/player/register", data).then((dto) => {
            if (dto.code === '00000000') {
                GameManager.Instance.Token = dto.token;
                Client.Instance.showPromptTip("注册成功");
                this.getPlayerInfo();
            } else {
                Client.Instance.showPromptDialog("注册失败：" + dto.msg);
            }
        }).catch((err) => {
            console.log("Register error: ", err);
            Client.Instance.showPromptDialog("注册失败，请检查网络");
        });
    }

    public onBackClicked() {
        this.loginGroup.active = true;
        this.registerGroup.active = false;
        this.hideCaptcha();
    }

    public onMaleToggle(event: Event) {
        if (!this.toggleMale.isChecked) return;
        this.sex = 1;
    }

    public onFemaleToggle(event: Event) {
        if (!this.toggleFemale.isChecked) return;
        this.sex = 2;
    }

    private getPlayerInfo() {
        GameManager.Instance.authGet("/player/info").then((dto) => {
            let errMsg: string = null;
            if (dto) {
                if (dto.code !== "00000000") {
                    errMsg = dto.msg;
                    if (!errMsg) {
                        errMsg = "unknown error";
                    }
                }
            } else {
                errMsg = "unknown error";
            }
            if (errMsg) {
                GameManager.Instance.Token = null;
                this.showLogin();
                console.log("Get player info error: ", errMsg);
                return;
            }
            GameManager.Instance.setPlayerInfo(dto);
            Client.Instance.onLoginSucceed();
        }).catch((err) => {
            GameManager.Instance.Token = null;
            this.showLogin();
            console.log("Get player info error: ", err);
        });
    }
}


