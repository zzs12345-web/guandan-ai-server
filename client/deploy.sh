#!/bin/bash
# NiuMa Cocos Creator H5 客户端部署脚本
# 适用于 Ubuntu 20.04/22.04

set -e

echo "========================================"
echo "NiuMa H5 客户端部署脚本"
echo "========================================"

# 配置变量
SERVER_IP="YOUR_HOST"
WEB_ROOT="/var/www/guandan-client"
NGINX_CONF="/etc/nginx/sites-available/guandan-client"

# 检查是否为 root
if [ "$EUID" -ne 0 ]; then 
    echo "请使用 sudo 运行此脚本"
    exit 1
fi

echo "1. 安装 Nginx..."
apt update
apt install -y nginx

echo "2. 创建网站目录..."
mkdir -p $WEB_ROOT
chown -R www-data:www-data $WEB_ROOT

echo "3. 配置 Nginx..."
cat > $NGINX_CONF << 'EOF'
server {
    listen 80;
    server_name _;
    
    root /var/www/niuma-client;
    index index.html;
    
    # WebSocket 代理
    location /ws/ {
        proxy_pass http://127.0.0.1:9098/;
        proxy_http_version 1.1;
        proxy_set_header Upgrade $http_upgrade;
        proxy_set_header Connection "upgrade";
        proxy_set_header Host $host;
        proxy_set_header X-Real-IP $remote_addr;
        proxy_set_header X-Forwarded-For $proxy_add_x_forwarded_for;
        proxy_connect_timeout 7d;
        proxy_send_timeout 7d;
        proxy_read_timeout 7d;
    }
    
    # 配置文件
    location /config.json {
        add_header Content-Type application/json;
        return 200 '{"httpHost":"http://SERVER_IP:18080","serverHost":"SERVER_IP","wsUrl":"ws://SERVER_IP/ws/"}';
    }
    
    # 静态资源缓存
    location ~* \.(js|css|png|jpg|jpeg|gif|ico|svg|woff|woff2|ttf|eot)$ {
        expires 7d;
        add_header Cache-Control "public, immutable";
    }
    
    # 默认路由
    location / {
        try_files $uri $uri/ /index.html;
    }
}
EOF

# 替换服务器 IP
sed -i "s/SERVER_IP/$SERVER_IP/g" $NGINX_CONF

# 启用站点
ln -sf $NGINX_CONF /etc/nginx/sites-enabled/
rm -f /etc/nginx/sites-enabled/default

# 测试配置
nginx -t

# 重启 Nginx
systemctl restart nginx
systemctl enable nginx

echo "4. 配置防火墙..."
ufw allow 80/tcp
ufw allow 9098/tcp

echo "========================================"
echo "部署完成！"
echo "========================================"
echo ""
echo "下一步："
echo "1. 在 Cocos Creator 中打包 H5 版本"
echo "2. 将 build/web-mobile 目录内容上传到 $WEB_ROOT"
echo "3. 访问 http://$SERVER_IP 即可游戏"
echo ""
echo "上传命令示例："
echo "  scp -r build/web-mobile/* user@$SERVER_IP:$WEB_ROOT/"
echo ""
