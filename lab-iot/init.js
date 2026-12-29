const lab = db.getSiblingDB("lab");
lab.createUser({user:"lector", pwd:process.env.MONGO_PASSWORD,
                roles:[{role:"readWrite",db:"lab"}]});
lab.telemetry.createIndex({received_at:-1});
